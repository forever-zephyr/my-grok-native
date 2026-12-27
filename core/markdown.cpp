#include "engine.hpp"
#include <cctype>
#include <set>

namespace native {
// Return display fragments. Original Markdown stays untouched for copy, context and backup.
Json richText(const Text& raw) {
    if(raw.size()>128*1024) return Json::array();
    Json runs=Json::array();
    auto put=[&](const char* style,const Text& value) {
        if(value.empty()) return;
        if(!runs.empty() && runs.back()[0]==style) runs.back()[1].get_ref<Text&>()+=value;
        else runs.push_back(Json::array({style,value}));
    };
    static const std::set<Text> keywords={"auto","bool","break","case","catch","class","const","def","else",
        "enum","false","False","for","from","fun","function","if","import","in","int","let","new","None",
        "null","public","private","return","static","struct","switch","throw","true","True","try","val","var",
        "void","while","yield"};
    bool code=false;
    for(size_t i=0;i<raw.size();){
        auto end=raw.find('\n',i);
        if(end==Text::npos) end=raw.size();
        Text line=raw.substr(i,end-i);
        if(!line.empty() && line.back()=='\r') line.pop_back();
        i=end+1;
        if(line.rfind("```",0)==0) {
            if(!code && line.size()>3) put("label",line.substr(3)+"\n");
            code=!code;
            continue;
        }
        if(code) {
            size_t pos=0;
            while(pos<line.size()){
                auto start=pos;
                if(std::isalpha(static_cast<unsigned char>(line[pos])) || line[pos]=='_'){
                    while(pos<line.size() && (std::isalnum(static_cast<unsigned char>(line[pos])) || line[pos]=='_')) ++pos;
                    auto word=line.substr(start,pos-start);
                    put(keywords.count(word)?"keyword":"code",word);
                } else {
                    while(pos<line.size() && !std::isalpha(static_cast<unsigned char>(line[pos])) && line[pos]!='_') ++pos;
                    put("code",line.substr(start,pos-start));
                }
                if(runs.size()>512) return Json::array();
            }
        } else {
            auto hashes=line.find_first_not_of('#');
            if(hashes>0 && hashes<=6 && hashes<line.size() && line[hashes]==' ') put("heading",line.substr(hashes+1));
            else if(line.rfind("> ",0)==0) put("quote","▎ "+line.substr(2));
            else {
                if(line.rfind("- ",0)==0 || line.rfind("* ",0)==0) line.replace(0,2,"• ");
                size_t p=0,start=0;
                while(p<line.size()){
                    size_t width=line[p]=='`'?1:(line.compare(p,2,"**")==0?2:0);
                    if(!width){++p;continue;}
                    auto close=line.find(width==1?"`":"**",p+width);
                    if(close==Text::npos){p+=width;continue;}
                    put("plain",line.substr(start,p-start));
                    put(width==1?"code":"bold",line.substr(p+width,close-p-width));
                    start=p=close+width;
                    if(runs.size()>512) return Json::array();
                }
                put("plain",line.substr(start));
            }
        }
        if(end<raw.size()) put(code?"code":"plain","\n");
        if(runs.size()>512) return Json::array();
    }
    if(runs.empty() || (runs.size()==1 && runs[0][0]=="plain")) return Json::array();
    return runs;
}
}
