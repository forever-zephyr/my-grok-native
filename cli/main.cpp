#include "internal.hpp"
#include <cstdlib>
#include <chrono>
#include <sys/file.h>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <set>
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
struct StoreLock {
    int fd;
    explicit StoreLock(const Text& path):fd(open(path.c_str(),O_RDWR|O_CREAT|O_NOFOLLOW|O_CLOEXEC,0600)){
        require(fd>=0,"无法打开数据库，请检查路径和权限");
        struct stat info{};
        if(fstat(fd,&info) || !S_ISREG(info.st_mode) || info.st_uid!=geteuid() || (info.st_mode&0077)){
            close(fd);
            throw Error{"请使用仅本人可读写的数据库文件（权限 600）"};
        }
        if(flock(fd,LOCK_EX|LOCK_NB)){
            close(fd);
            throw Error{"正在使用此数据库，请稍后重试"};
        }
    }
    ~StoreLock(){close(fd);}
    StoreLock(const StoreLock&)=delete;
    StoreLock& operator=(const StoreLock&)=delete;
};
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
Text readFile(std::istream& input,size_t limit=MaxFile){
    Text bytes;
    char chunk[8192];
    while(input.read(chunk,sizeof(chunk)) || input.gcount()){
        bytes.append(chunk,input.gcount());
        require(bytes.size()<=limit,limit==MaxFile?"输入超过 16 MiB":"账号清单超过 512 KiB");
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
  login 名称 --consent [代理]  在本机浏览器授权使用 ChatGPT 套餐额度
  logout --confirm      退出当前账号，保留历史
  web 名称              创建离线官网记录
  model 模型            切换默认模型，指定 --chat 时仅切换该对话
  代理认证              api/login 可通过 MYGROK_PROXY_AUTH 提供 用户名:密码
  use ID                切换账号
  labels 分组 标签 备注 pin|normal   整理当前账号，空字符串清除对应字段
  proxy 地址 [--confirm] ID...   默认预览，确认后批量修改 Grok API 代理，direct 表示直连
  batch 路径 [--confirm]   预览 CSV 或 JSON 账号清单，确认后仅新增，重名跳过
  search 关键词 [页码]   搜索所有本机账号，每页 30 条，从 1 开始
  models                刷新模型
  history [页码] [--filter draft|pinned|marked] [--search 关键词]
                        当前账号和文件夹的对话，默认第 1 页、无筛选，每页最多 50 条
                        draft 有草稿，pinned 已置顶，marked 有收藏消息，可同时搜索标题和问答
  pin --confirm ID...   置顶所选对话
  unpin --confirm ID... 取消所选对话的置顶
  ask 问题              流式对话，问题为 - 时读取标准输入
  record 问题 回答      在官网记录账号保存问答
  show 对话ID [轮次ID]  查看最新一页或指定轮次之前的记录
  export 路径 [--chats ID...]  新建 JSON 备份（默认明文，设置 MYGROK_BACKUP_PASSWORD 加密）
                        默认备份全部账号，--owner 限定账号，--owner 配合 --chat 限定单条对话
  markdown 路径 --chats ID...  按输入顺序合并为一个明文 Markdown 文件，备份密码不生效
  批量对话              --chats 和 pin/unpin 使用 history 中 1 至 50 个不同的对话 ID
                        默认当前账号，可用 --owner 指定，不能与 --chat 混用。导出不覆盖已有文件
  config 路径           仅导出配置，密码规则与 export 相同
  preview 路径          预览配置或完整备份，不写入账号，输出 JSON 摘要 receipt 和账号序号 index
  import 路径           默认导入文件中全部账号
  import 路径 --receipt 摘要 序号...   按文件顺序导入所选账号，使用预览中的序号，从 0 开始
                        预览和导入加密文件时均使用 MYGROK_BACKUP_PASSWORD
  dav 操作              check 测试、sync 合并、push 本机优先、pull 远端优先、
                        both 保留冲突双方、undo 恢复上次配置
  dav history --confirm 加密同步当前账号全部文字问答，不含附件和凭据
  WebDAV 环境变量       MYGROK_DAV_URL 为 HTTPS 文件地址，MYGROK_DAV_USER 与
                        MYGROK_DAV_PASSWORD 可选，MYGROK_SYNC_PASSWORD 加密配置
  exec                  从标准输入读取一条共享引擎 JSON 命令
  --db 路径             默认 $XDG_DATA_HOME/mygrok/chat.db 或 ~/.local/share/mygrok/chat.db
  --owner ID            默认当前账号，api/login/local/web 指定时编辑
  --chat ID             默认新对话，指定时续聊
  -d, -debug, --debug   诊断日志，默认关闭
  -color                终端彩色日志，默认关闭，尊重 NO_COLOR
  -h, --help            显示帮助
  -v, --version, --verison  显示版本
凭据使用 MYGROK_VAULT_PASSWORD（至少 12 字节）加密保存，可在终端按提示输入。
示例
  mygrok accounts
  mygrok --owner ACCOUNT labels 工作 项目组 "每周核对" pin
  mygrok proxy socks5h://localhost:1080 --confirm ID1 ID2
  mygrok batch list.csv --confirm
  mygrok search 会议 2
  mygrok history
  mygrok --owner ACCOUNT history 1 --filter marked --search "会议记录"
  mygrok pin --confirm CHAT1 CHAT2
  mygrok unpin --confirm CHAT1 CHAT2
  mygrok export backup.json
  mygrok --owner ACCOUNT export selected.json --chats CHAT2 CHAT1
  mygrok markdown selected.md --chats CHAT2 CHAT1
  mygrok preview backup.json
  # 将上一步输出的 receipt 赋给 RECEIPT，选择 index 为 0 和 2 的账号
  mygrok import backup.json --receipt "$RECEIPT" 0 2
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
        else if(flag=="--owner"){
            require(owner.empty(),"请只指定一次 --owner");
            owner=next();
            require(!owner.empty(),"--owner 需要账号 ID");
        }else if(flag=="--chat"){
            require(chat.empty(),"请只指定一次 --chat");
            chat=next();
            require(!chat.empty(),"--chat 需要对话 ID");
        }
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
    StoreLock lock(path);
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
        auto started=std::chrono::steady_clock::now();
        auto result=run(path,request,vault,[&](const Text& part){
            if(cmd=="ask") std::cout<<part<<std::flush;
        },stop,https,{},[](const Text& url){
            require(isatty(STDERR_FILENO),"请在交互式终端完成授权，避免登录链接写入日志");
            logLine("INFO","请在本机浏览器中打开 "+url);
        });
        if(debug){
            auto elapsed=std::chrono::steady_clock::now()-started;
            logLine("DEBUG","引擎耗时 "+std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count())+" ms");
        }
        if(result.contains("error")) throw Error{result.at("error").get<Text>()};
        return result;
    };
    logLine("INFO","开始处理");
    Json j={{"owner",owner},{"chat",chat}};
    auto selectChats=[&]{
        require(chat.empty(),"选择多条对话时不能同时使用 --chat");
        require(pos<argc && argc-pos<=50,"请选择 1 至 50 条对话");
        std::set<Text> seen;
        Json ids=Json::array();
        while(pos<argc){
            auto id=next();
            require(id.size()==32 && id.find_first_not_of("0123456789abcdef")==Text::npos,
                    "请使用 history 列出的对话 ID");
            require(seen.insert(id).second,"请勿重复选择同一条对话");
            ids.push_back(id);
        }
        if(owner.empty()) j["owner"]=call(R"({"op":"view"})").at("owner");
        require(j.at("owner")!="","请先选择一个账号");
        j["ids"]=std::move(ids);
    };
    Text raw,out;
    if(cmd=="exec") raw=detail::parse(readFile(std::cin)).dump();
    else if(cmd=="preview" || cmd=="import"){
        auto source=next();
        auto pass=env("MYGROK_BACKUP_PASSWORD");
        require(pass.find_first_of("\r\n")==Text::npos,"备份密码不能换行");
        // Only the exact legacy form may import the entire file. Never retry a failed selection as a full import.
        if(cmd=="import" && pos==argc) raw="LOCKED\n"+pass+"\n";
        else{
            Json options={{"password",pass},{"originals",false}};
            if(cmd=="preview") require(pos==argc,"preview 只接受一个文件路径");
            else{
                require(next()=="--receipt","请选择 import 路径 --receipt 摘要 序号...");
                auto receipt=next();
                require(receipt.size()==64 && receipt.find_first_not_of("0123456789abcdef")==Text::npos,
                        "请提供 preview 返回的 64 位十六进制摘要");
                require(pos<argc && argc-pos<=256,"请选择 1 到 256 个账号");
                std::set<int> indices;
                while(pos<argc){
                    auto value=next();
                    require(!value.empty() && value.size()<=3 && value.find_first_not_of("0123456789")==Text::npos,
                            "请使用预览中的整数序号，从 0 开始");
                    int index=std::stoi(value);
                    require(index<256 && indices.insert(index).second,"账号序号须在 0 到 255 之间且不能重复");
                }
                options["receipt"]=receipt;
                options["selection"]=indices;
            }
            raw=(cmd=="preview"?"REVIEW\n":"APPLY!\n")+options.dump()+"\n";
        }
        std::ifstream file(source,std::ios::binary);
        require(bool(file),"无法打开导入文件");
        raw+=readFile(file);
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
    }else if(cmd=="export" || cmd=="config" || cmd=="markdown"){
        out=next();
        require(!out.empty() && out.rfind("--",0)!=0,"请先指定导出文件路径");
        if(cmd=="markdown" || pos<argc){
            require(cmd!="config","config 只导出账号配置，不接受对话参数");
            require(pos<argc && next()=="--chats","请在文件路径后使用 --chats ID...");
            selectChats();
        }
        if(cmd=="markdown"){
            j["op"]="transcript";
            logLine("INFO","Markdown 为明文文件，不使用备份密码加密");
        }else{
            j["config"]=cmd=="config";
            j["op"]="export";j["password"]=env("MYGROK_BACKUP_PASSWORD");
        }
    }else if(cmd=="pin" || cmd=="unpin"){
        require(pos<argc && next()=="--confirm","请用 --confirm ID... 确认操作");
        selectChats();
        j["op"]="organize";j["action"]="pin";j["enabled"]=cmd=="pin";j["folder"]="";
    }else if(cmd=="login"){
        j["name"]=next();
        require(next()=="--consent","请用 --consent 确认使用 ChatGPT 套餐额度");
        j["op"]="loginGPT";j["consent"]=true;
        j["proxy"]=pos<argc?next():"";
        j["auth"]=env("MYGROK_PROXY_AUTH");
    }else if(cmd=="logout" || cmd=="model"){
        if(owner.empty()) j["owner"]=call(R"({"op":"view"})").at("owner");
        if(cmd=="logout"){
            require(next()=="--confirm","请用 --confirm 确认退出账号");
            j["op"]="logout";
        }else{
            j["op"]="switchModel";j["model"]=next();
        }
    }else if(cmd=="local" || cmd=="web" || cmd=="api"){
        j["op"]=cmd=="local"?"saveLocal":cmd=="web"?"saveWeb":"save";
        j["name"]=next();
        if(cmd!="web") j["model"]=next();
        if(cmd=="api"){
            j["proxy"]=pos<argc?next():"";
            j["auth"]=env("MYGROK_PROXY_AUTH");
            j["key"]=secret("MYGROK_API_KEY","Grok API Key: ");
        }
    }else if(cmd=="use"){j["op"]="activate";j["owner"]=next();}
    else if(cmd=="labels"){
        j["op"]="labels";
        if(owner.empty()) j["owner"]=call(R"({"op":"view"})").at("owner");
        j["id"]=j.at("owner");
        j["group"]=next();j["tags"]=next();j["note"]=next();
        auto mode=next();
        require(mode=="pin" || mode=="normal","请选择 pin 或 normal");
        j["pinned"]=mode=="pin";
    }else if(cmd=="proxy"){
        auto proxy=next();
        require(!detail::trim(proxy).empty(),"请填写代理，直连请用 direct");
        const bool apply=pos<argc && Text(argv[pos])=="--confirm";
        if(apply) ++pos;
        j["op"]=apply?"batchProxy":"previewProxy";j["confirmed"]=apply;j["proxy"]=proxy=="direct"?"":proxy;
        j["ids"]=Json::array();
        while(pos<argc) j["ids"].push_back(next());
    }else if(cmd=="batch"){
        std::ifstream input(next(),std::ios::binary);
        require(bool(input),"无法打开账号清单");
        j["op"]="previewAccounts";j["text"]=readFile(input,512*1024);
        if(pos<argc){
            require(next()=="--confirm","请先预览清单，用 --confirm 确认新增");
            auto report=call(j.dump());
            j["preview"]=report.at("items");j["op"]="addAccounts";
        }
    }else if(cmd=="accounts" || cmd=="history" || cmd=="show" || cmd=="search"){
        j["op"]="view";
        if(cmd=="search"){j["op"]="globalSearch";j["query"]=next();}
        if(cmd=="show"){
            j["chat"]=next();
            if(pos<argc) j["before"]=next();
        }else if((cmd=="history" || cmd=="search") && pos<argc && Text(argv[pos]).rfind("--",0)!=0){
            auto page=next();
            require(!page.empty() && page.size()<=6 && page.find_first_not_of("0123456789")==Text::npos &&
                    std::stoi(page)>0 && std::stoi(page)<=100001,"请输入有效页码（从 1 开始）");
            j["page"]=std::stoi(page)-1;
        }
        while(cmd=="history" && pos<argc){
            auto flag=next();
            if(flag=="--filter"){
                require(!j.contains("historyFilter"),"只能指定一次 --filter");
                auto filter=next();
                require(filter=="draft" || filter=="pinned" || filter=="marked",
                        "--filter 可选 draft、pinned 或 marked");
                j["historyFilter"]=filter;
            }else if(flag=="--search"){
                require(!j.contains("search"),"只能指定一次 --search");
                auto query=next();
                require(!detail::trim(query).empty() && query.rfind("--",0)!=0,"请在 --search 后指定关键词");
                j["search"]=query;
            }else throw Error{"请按 history [页码] [--filter 类型] [--search 关键词] 使用"};
        }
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
    if((cmd=="export" || cmd=="markdown") && j.contains("ids"))
        require(result.value("exportedChats",size_t(0))==j.at("ids").size(),"导出范围与选择不一致，请重新选择对话");
    if(cmd=="export" || cmd=="config") createFile(out,result.at("backup").dump());
    else if(cmd=="markdown") createFile(out,result.at("markdown").get_ref<const Text&>());
    else if(cmd=="pin" || cmd=="unpin")
        std::cout<<(cmd=="pin"?"已置顶 ":"已取消置顶 ")<<j.at("ids").size()<<" 条对话\n";
    else if(cmd=="dav") std::cout<<result.at("summary").get<Text>()<<'\n';
    else if(cmd=="ask"){std::cout<<'\n';logLine("INFO","对话 ID "+result.at("chat").get<Text>());}
    else if(cmd=="accounts"){
        auto& accounts=result.at("accounts");
        std::stable_sort(accounts.begin(),accounts.end(),[](const Json& a,const Json& b){
            if(a.at("pinned")!=b.at("pinned")) return a.at("pinned")==true;
            return a.at("recent")>b.at("recent");
        });
        std::cout<<accounts.dump(2)<<'\n';
    }else if((cmd=="batch" || cmd=="proxy") && result.contains("summary")) std::cout<<result.at("summary").get<Text>()<<'\n';
    else if(cmd=="labels") std::cout<<"已更新账号设置\n";
    else if(cmd=="history"){
        std::cout<<result.at("chats").dump(2)<<'\n';
        if(result.value("more",false)){
            Text hint="下一页使用 history "+std::to_string(result.at("page").get<int>()+2);
            if(j.contains("historyFilter")) hint+=" --filter "+j.at("historyFilter").get<Text>();
            if(j.contains("search")) hint+=" --search 原关键词";
            logLine("INFO",hint);
        }
    }
    else if(cmd=="show"){
        std::cout<<result.at("turns").dump(2)<<'\n';
        if(result.value("older",false)) logLine("INFO","更早记录使用 show "+result.at("chat").get<Text>()+" "+
                                              result.at("turns").front().at("id").get<Text>());
    }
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
