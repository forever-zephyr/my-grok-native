#include "engine.hpp"
#include <md4c.h>
extern "C" {
#include <entity.h>
}
#include <charconv>
#include <set>
#include <string_view>

namespace native {
namespace {
Text character(unsigned code) {
    if(code==0 || code>0x10ffff || (code>=0xd800 && code<=0xdfff)) return "�";
    if(code<128) return Text(1,char(code));
    Text out;
    if(code>=0x10000) out+=char(0xf0|(code>>18));
    if(code>=0x800) out+=char((code<0x10000?0xe0:0x80)|((code>>12)&63));
    out+=char((code<0x800?0xc0:0x80)|((code>>6)&63));
    out+=char(0x80|(code&63));
    return out;
}
Text entity(const Text& name) {
    if(name.size()>3 && name[1]=='#'){
        bool hex=name[2]=='x'||name[2]=='X';
        unsigned code=0;
        auto last=name.data()+name.size()-1;
        auto r=std::from_chars(name.data()+(hex?3:2),last,code,hex?16:10);
        if(r.ec==std::errc{} && r.ptr==last) return character(code);
    }else if(const auto* e=entity_lookup(name.data(),name.size())){
        return character(e->codepoints[0])+(e->codepoints[1]?character(e->codepoints[1]):"");
    }
    return name;
}

// TSV is copied only on request. Keep each cell on one line and discourage
// spreadsheet formula interpretation without changing displayed or stored text.
Text clipboardTable(const Json& rows){
    Text result;
    for(size_t n=0;n<rows.size();++n){
        const auto& row=rows[n];
        if(n) result+="\r\n";
        for(size_t i=0;i<row.size();++i){
            if(i) result+='\t';
            auto text=row[i].get<Text>();
            for(char& c:text) if(static_cast<unsigned char>(c)<32) c=' ';
            auto first=text.find_first_not_of(' ');
            if(first!=Text::npos && std::string_view("=+-@").find(text[first])!=Text::npos) result+='\'';
            result+=text;
        }
    }
    return result;
}

struct Renderer {
    Json runs=Json::array(),blocks=Json::array();
    bool collect=false,inBlock=false;
    size_t total=0,cells=0,tableCount=0,codeStyles=0;
    Json table;
    bool inTable=false;
    bool newline=true,heading=false;
    int quote=0,em=0,strong=0,strike=0,link=0;
    struct List { bool ordered; unsigned next; };
    std::vector<List> lists;

    void put(const char* style,const Text& value){
        if(value.empty()) return;
        total+=value.size();
        if(total>256*1024 || runs.size()>=768) throw Error{"样式过多"};
        if(inTable){
            auto& cell=table["rows"].back().back().get_ref<Text&>();
            if(cell.size()+value.size()>4096) throw Error{"表格单元格过长"};
            cell+=value;
            return;
        }
        auto& dest=inBlock?blocks.back()["spans"]:runs;
        if(inBlock && codeStyles>=512){
            // Drop decoration only. The complete block is retained for copying.
            dest.clear();
            return;
        }
        if(!dest.empty() && dest.back()[0]==style) dest.back()[1].get_ref<Text&>()+=value;
        else {
            dest.push_back(Json::array({style,value}));
            if(inBlock) ++codeStyles;
        }
        newline=value.back()=='\n';
    }
    void br(){if(!newline) put("plain","\n");}
    void highlight(const Text& text){
        static const std::set<Text> keywords={"auto","bool","break","case","catch","class","const","def","else",
            "enum","false","False","for","from","fun","function","if","import","in","int","let","new","None",
            "null","public","private","return","static","struct","switch","throw","true","True","try","val","var",
            "void","while","yield"};
        auto isWord=[](char c){return (c>='A' && c<='Z') || (c>='a' && c<='z') || c=='_' || (c>='0' && c<='9');};
        size_t start=0;
        for(size_t i=0;i<text.size();){
            if(!isWord(text[i])){++i;continue;}
            size_t j=i++;
            while(i<text.size() && isWord(text[i])) ++i;
            if(i-j<=10 && keywords.count(text.substr(j,i-j))){
                put("code",text.substr(start,j-start));
                put("keyword",text.substr(j,i-j));
                start=i;
            }
        }
        put("code",text.substr(start));
    }
    void block(MD_BLOCKTYPE type,void* detail,bool entering){
        if(runs.size()>=768) throw Error{"样式过多"};
        if(!entering){
            switch(type){
            case MD_BLOCK_OL: case MD_BLOCK_UL:lists.pop_back();break;
            case MD_BLOCK_CODE:
                if(inBlock){
                    if(blocks.back().at("text")=="") blocks.erase(blocks.size()-1);
                    else runs.push_back(Json::array({"block",blocks.size()-1}));
                    inBlock=false;
                    newline=true;
                }
                break;
            case MD_BLOCK_QUOTE:--quote;break;
            case MD_BLOCK_H:heading=false;break;
            case MD_BLOCK_TH:case MD_BLOCK_TD:case MD_BLOCK_THEAD:case MD_BLOCK_TBODY:return;
            case MD_BLOCK_TR:
                if(table["rows"].back().size()!=table["align"].size()) throw Error{"表格列数不一致"};
                return;
            case MD_BLOCK_TABLE:
                inTable=false;
                table["tsv"]=clipboardTable(table.at("rows"));
                runs.push_back(Json::array({"table",std::move(table)}));
                newline=true;
                return;
            default:break;
            }
            if(type!=MD_BLOCK_DOC) br();
            return;
        }
        switch(type){
        case MD_BLOCK_QUOTE:++quote;break;
        case MD_BLOCK_P:if(quote) put("quote","▎ ");break;
        case MD_BLOCK_OL:lists.push_back({true,static_cast<MD_BLOCK_OL_DETAIL*>(detail)->start});break;
        case MD_BLOCK_UL:lists.push_back({false,0});break;
        case MD_BLOCK_LI:{
            if(lists.empty() || lists.size()>32) throw Error{"列表嵌套过深"};
            br();
            auto& list=lists.back();
            auto item=static_cast<MD_BLOCK_LI_DETAIL*>(detail);
            Text prefix(lists.size()*2-2,' ');
            if(item->is_task) prefix+=item->task_mark==' '?"☐ ":"☑ ";
            else prefix+=list.ordered?std::to_string(list.next++)+". ":"• ";
            put("label",prefix);break;
        }
        case MD_BLOCK_H:heading=true;break;
        case MD_BLOCK_HR:put("label","────────");break;
        case MD_BLOCK_TABLE:{
            auto info=static_cast<MD_BLOCK_TABLE_DETAIL*>(detail);
            if(++tableCount>16 || !info->col_count || info->col_count>16 ||
               info->head_row_count!=1 || info->body_row_count>=512) throw Error{"表格过大"};
            table={{"rows",Json::array()},{"align",Json::array()}};
            inTable=true;
            break;
        }
        case MD_BLOCK_TR:table["rows"].push_back(Json::array());break;
        case MD_BLOCK_TH:case MD_BLOCK_TD:{
            if(++cells>512) throw Error{"表格过大"};
            if(type==MD_BLOCK_TH){
                auto align=static_cast<MD_BLOCK_TD_DETAIL*>(detail)->align;
                table["align"].push_back(align==MD_ALIGN_RIGHT?"right":align==MD_ALIGN_CENTER?"center":"left");
            }
            table["rows"].back().push_back("");
            break;
        }
        case MD_BLOCK_CODE:{
            auto& lang=static_cast<MD_BLOCK_CODE_DETAIL*>(detail)->lang;
            Text label;
            if(lang.size && lang.size<=64){
                label.assign(lang.text,lang.size);
            }
            inBlock=collect && blocks.size()<64;
            if(inBlock) blocks.push_back({{"lang",label},{"text",""},{"spans",Json::array()}});
            else if(!label.empty()) put("label",label+"\n");
            break;
        }
        default:break;
        }
    }
    void span(MD_SPANTYPE type,void* detail,bool entering){
        int offset=entering?1:-1;
        switch(type){
        case MD_SPAN_EM:em+=offset;break;
        case MD_SPAN_STRONG:strong+=offset;break;
        case MD_SPAN_DEL:strike+=offset;break;
        case MD_SPAN_IMG:if(entering) put("label","[图片] ");break;
        case MD_SPAN_A:{
            link+=offset;
            auto& a=*static_cast<MD_SPAN_A_DETAIL*>(detail);
            if(!entering && !a.is_autolink && a.href.size>0 && a.href.size<=2048){
                Text url(a.href.text,a.href.size);
                if(url.rfind("https://",0)==0 || url.rfind("http://",0)==0) put("link"," ("+url+")");
            }
            break;
        }
        default:break;
        }
    }
    void text(MD_TEXTTYPE type,Text value){
        if(type==MD_TEXT_CODE){
            if(inBlock) blocks.back()["text"].get_ref<Text&>()+=value;
            if(inTable || (inBlock && codeStyles>=512)) put("code",value);
            else highlight(value);
            return;
        }
        if(type==MD_TEXT_BR || type==MD_TEXT_SOFTBR){put("plain","\n");return;}
        if(type==MD_TEXT_ENTITY) value=entity(value);
        if(type==MD_TEXT_NULLCHAR) value="�";
        const char* style=heading?"heading":link?"link":strike?"strike":strong && em?"boldItalic":
            strong?"bold":em?"italic":quote?"quote":"plain";
        put(style,value);
    }
};
}

// Markdown is untrusted display data. Never interpret HTML, fetch media, or
// dispatch links. A failed or over-budget render falls back to the raw reply.
Json richText(const Text& raw,Json* blocks){
    if(blocks) *blocks=Json::array();
    if(raw.empty() || raw.size()>128*1024) return Json::array();
    Renderer view;
    view.collect=blocks!=nullptr;
    MD_PARSER parser{};
    parser.flags=MD_FLAG_NOHTML|MD_FLAG_TABLES|MD_FLAG_STRIKETHROUGH|MD_FLAG_TASKLISTS|MD_FLAG_PERMISSIVEURLAUTOLINKS;
    parser.enter_block=[](MD_BLOCKTYPE t,void* d,void* p) noexcept {
        try{static_cast<Renderer*>(p)->block(t,d,true);return 0;}catch(...){return 1;}
    };
    parser.leave_block=[](MD_BLOCKTYPE t,void* d,void* p) noexcept {
        try{static_cast<Renderer*>(p)->block(t,d,false);return 0;}catch(...){return 1;}
    };
    parser.enter_span=[](MD_SPANTYPE t,void* d,void* p) noexcept {
        try{static_cast<Renderer*>(p)->span(t,d,true);return 0;}catch(...){return 1;}
    };
    parser.leave_span=[](MD_SPANTYPE t,void* d,void* p) noexcept {
        try{static_cast<Renderer*>(p)->span(t,d,false);return 0;}catch(...){return 1;}
    };
    parser.text=[](MD_TEXTTYPE t,const MD_CHAR* s,MD_SIZE n,void* p) noexcept {
        try{static_cast<Renderer*>(p)->text(t,Text(s,n));return 0;}catch(...){return 1;}
    };
    if(md_parse(raw.data(),static_cast<MD_SIZE>(raw.size()),&parser,&view)!=0) return Json::array();
    if(blocks) *blocks=std::move(view.blocks);
    auto& runs=view.runs;
    if(runs.size()==1 && runs[0][0]=="plain" && (runs[0][1]==raw || runs[0][1]==raw+"\n")) return Json::array();
    return std::move(runs);
}
}
