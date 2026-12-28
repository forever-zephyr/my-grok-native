#include "internal.hpp"
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>

using namespace native;
using detail::require;
namespace {
bool debug=false,color=false;
void logLine(const char* level,const Text& message){
    auto now=std::time(nullptr);
    std::cerr<<std::put_time(std::localtime(&now),"%F %T ")<<(color?"\033[36m":"")
             <<'['<<level<<']'<<(color?"\033[0m":"")<<' '<<message<<'\n';
}
Text env(const char* key){
    auto value=std::getenv(key);
    return value?value:"";
}
Text secret(const char* key,const char* label){
    auto value=env(key);
    if(value.empty() && isatty(STDIN_FILENO)){
        auto raw=getpass(label);
        if(raw) value=raw;
    }
    require(!value.empty(),"缺少凭据，请在终端输入或设置帮助中指定的环境变量");
    return value;
}
Text readFile(std::istream& input){
    Text bytes;
    char chunk[8192];
    while(input.read(chunk,sizeof(chunk)) || input.gcount()){
        bytes.append(chunk,input.gcount());
        require(bytes.size()<=MaxFile,"输入超过 16 MiB");
    }
    require(input.eof() && !input.bad(),"读取失败");
    return bytes;
}
void createFile(const Text& path,const Text& data){
    int fd=open(path.c_str(),O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC,0600);
    require(fd>=0,"无法创建文件，请选择不存在的路径");
    size_t offset=0;
    while(offset<data.size()){
        auto n=write(fd,data.data()+offset,data.size()-offset);
        if(n<=0) break;
        offset+=n;
    }
    if(close(fd) || offset!=data.size()){
        unlink(path.c_str());
        throw Error{"文件写入失败"};
    }
}
void help(){
    std::cout<<R"(My Grok Native v)" MYGROK_VERSION R"(
用法 mygrok [选项] 命令 [参数]
  accounts (默认)       列出账号和 ID
  local 名称 模型       创建本机模型账号，连接 127.0.0.1:8080
  api 名称 模型 [代理]  添加 Grok API 账号，默认直连，密钥用 MYGROK_API_KEY
  web 名称              创建离线官网记录
  use ID                切换账号
  models | history      刷新模型或列出对话
  ask 问题              流式对话，问题为 - 时读取标准输入
  record 问题 回答      在官网记录账号保存问答
  show 对话ID           查看对话
  export 路径           新建 JSON 备份（默认明文，设置 MYGROK_BACKUP_PASSWORD 加密）
  config 路径           仅导出配置，密码规则与 export 相同
  import 路径           导入配置或完整备份，加密文件使用同一密码
  dav 操作              check 测试、sync 合并、push 本机优先、pull 远端优先、
                        both 保留冲突双方、undo 恢复上次配置
  dav history --confirm 加密同步当前账号全部文字问答，不含附件和凭据
  WebDAV 环境变量       MYGROK_DAV_URL 为 HTTPS 文件地址，MYGROK_DAV_USER 与
                        MYGROK_DAV_PASSWORD 可选，MYGROK_SYNC_PASSWORD 加密配置
  exec                  从标准输入读取一条共享引擎 JSON 命令
  --db 路径             默认 $XDG_DATA_HOME/mygrok/chat.db 或 ~/.local/share/mygrok/chat.db
  --owner ID            默认当前账号，api/local/web 指定时编辑
  --chat ID             默认新对话，指定时续聊
  -d, -debug, --debug   诊断日志，默认关闭
  -color                终端彩色日志，默认关闭，尊重 NO_COLOR
  -h, --help            显示帮助
  -v, --version, --verison  显示版本
凭据使用 MYGROK_VAULT_PASSWORD（至少 12 字节）加密保存，可在终端按提示输入。
示例
  mygrok accounts
  mygrok --db ./chat.db --owner ACCOUNT --chat CHAT -d -color ask "继续"
)";
}
int execute(int argc,char** argv){
    umask(0077);
    Text path,owner,chat;
    int pos=1;
    auto next=[&]()->Text{require(pos<argc,"缺少参数，请查看 -h");return argv[pos++];};
    while(pos<argc && argv[pos][0]=='-'){
        auto flag=next();
        if(flag=="--version" || flag=="--verison" || flag=="-v"){
            std::cout<<"My Grok Native v" MYGROK_VERSION "\n";return 0;
        }
        if(flag=="-h" || flag=="--help"){help();return 0;}
        if(flag=="-d" || flag=="--debug" || flag=="-debug") debug=true;
        else if(flag=="-color") color=isatty(STDERR_FILENO) && !std::getenv("NO_COLOR") && env("TERM")!="dumb";
        else if(flag=="--db") path=next();
        else if(flag=="--owner") owner=next();
        else if(flag=="--chat") chat=next();
        else throw Error{"未知选项，请查看 -h"};
    }
    auto cmd=pos<argc?next():Text("accounts");
    if(path.empty()){
        Text root=env("XDG_DATA_HOME");
        if(root.empty()){
            require(!env("HOME").empty(),"请用 --db 指定数据库");
            root=env("HOME")+"/.local/share";
        }
        std::filesystem::create_directories(root+"/mygrok");
        path=root+"/mygrok/chat.db";
    }
    std::atomic_bool stop{false};
    Text master;
    auto vault=[&](bool seal,const Text& id,const Text& data)->Text{
        if(master.empty()) master=secret("MYGROK_VAULT_PASSWORD","本机凭据密码: ");
        if(seal) return detail::encryptBackup({{"purpose","vault-1"},{"id",id},{"data",data}},master).dump();
        auto entry=detail::decryptBackup(detail::parse(data),master);
        require(entry.at("purpose")=="vault-1" && entry.at("id")==id,"凭据与账号不匹配");
        return entry.at("data").get<Text>();
    };
    auto call=[&](const Text& request){
        if(debug) logLine("DEBUG","调用 C++ 引擎，使用 SQLite 本地存储");
        auto result=run(path,request,vault,[&](const Text& part){
            if(cmd=="ask") std::cout<<part<<std::flush;
        },stop,https,{},[](const Text& url){std::cerr<<"请在本机浏览器中打开 "<<url<<'\n';});
        if(result.contains("error")) throw Error{result.at("error").get<Text>()};
        return result;
    };
    logLine("INFO","开始处理");
    Json j={{"owner",owner},{"chat",chat}};
    Text raw,out;
    if(cmd=="exec") raw=detail::parse(readFile(std::cin)).dump();
    else if(cmd=="import"){
        std::ifstream file(next(),std::ios::binary);
        auto pass=env("MYGROK_BACKUP_PASSWORD");
        require(pass.find_first_of("\r\n")==Text::npos,"备份密码不能换行");
        raw="LOCKED\n"+pass+"\n"+readFile(file);
    }else if(cmd=="dav"){
        auto action=next();
        j["op"]="dav";j["action"]=action;
        if(action=="history"){
            require(next()=="--confirm","请用 dav history --confirm 确认同步当前账号全部文字问答");
            if(owner.empty()) j["owner"]=call(R"({"op":"view"})").at("owner");
            j["confirmed"]=true;
        }
        if(action!="undo"){
            j["url"]=env("MYGROK_DAV_URL");j["user"]=env("MYGROK_DAV_USER");
            j["auth"]=env("MYGROK_DAV_PASSWORD");
            j["password"]=secret("MYGROK_SYNC_PASSWORD","同步加密密码: ");
        }
    }else if(cmd=="export" || cmd=="config"){
        j["config"]=cmd=="config";
        out=next();j["op"]="export";j["password"]=env("MYGROK_BACKUP_PASSWORD");
    }else if(cmd=="local" || cmd=="web" || cmd=="api"){
        j["op"]=cmd=="local"?"saveLocal":cmd=="web"?"saveWeb":"save";
        j["name"]=next();
        if(cmd!="web") j["model"]=next();
        if(cmd=="api"){
            j["proxy"]=pos<argc?next():"";
            j["key"]=secret("MYGROK_API_KEY","Grok API Key: ");
        }
    }else if(cmd=="use"){j["op"]="activate";j["owner"]=next();}
    else if(cmd=="accounts" || cmd=="history" || cmd=="show"){
        j["op"]="view";
        if(cmd=="show") j["chat"]=next();
    }else if(cmd=="ask" || cmd=="record" || cmd=="models"){
        j["op"]=cmd=="ask"?"send":cmd.c_str();
        if(cmd!="models"){
            Text text=next();
            j["text"]=text=="-"?readFile(std::cin):text;
            if(cmd=="record") j["answer"]=next();
        }
        if(owner.empty()) j["owner"]=call(R"({"op":"view"})").at("owner");
    }else throw Error{"未知命令，请查看 -h"};
    require(pos==argc,"多余参数，请查看 -h");
    auto result=call(raw.empty()?j.dump():raw);
    if(cmd=="export" || cmd=="config") createFile(out,result.at("backup").dump());
    else if(cmd=="dav") std::cout<<result.at("summary").get<Text>()<<'\n';
    else if(cmd=="ask"){std::cout<<'\n';logLine("INFO","对话 ID "+result.at("chat").get<Text>());}
    else if(cmd=="accounts") std::cout<<result.at("accounts").dump(2)<<'\n';
    else if(cmd=="history") std::cout<<result.at("chats").dump(2)<<'\n';
    else if(cmd=="show") std::cout<<result.at("turns").dump(2)<<'\n';
    else std::cout<<result.dump(2)<<'\n';
    logLine("INFO","完成");
    return 0;
}
}
int main(int argc,char** argv){
    try{return execute(argc,argv);}
    catch(const Error& e){logLine("ERROR",e.message);}
    catch(...){logLine("ERROR","请检查文件、数据库或 JSON 参数");}
    return 1;
}
