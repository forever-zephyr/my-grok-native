#pragma once
#include "internal.hpp"

namespace native::detail {
// A missing row always means the original 20-turn policy. Only a new chat
// inherits the account default. Imports never activate a prompt implicitly.
struct ChatContext {
    Text prompt;
    unsigned rounds=20;
    bool review=false;

    static ChatContext read(Db& d,const Text& owner,const Text& chat){
        Query row(d,chat.empty()?"SELECT prompt,rounds,review FROM profile_context WHERE owner=?":
                                 "SELECT prompt,rounds,review FROM chat_context WHERE chat=?",
                  {chat.empty()?owner:chat});
        if(!row.next()) return {};
        auto rounds=std::stoul(row.get(1));
        require(rounds<=20,"历史轮数无效，请重新设置");
        return {row.get(0),unsigned(rounds),row.get(2)!="0"};
    }
    static ChatContext from(const Json& value,bool imported){
        require(value.is_object() && value.size()==2 && value.at("rounds").is_number_integer());
        auto rounds=value.at("rounds").get<uint64_t>();
        require(rounds<=20,"历史轮数须为 0 到 20");
        auto raw=trim(field(value,"prompt",8192,true));
        Text prompt;
        prompt.reserve(raw.size());
        for(size_t i=0;i<raw.size();++i){
            if(raw[i]=='\r'){
                if(i+1<raw.size() && raw[i+1]=='\n') ++i;
                prompt+='\n';
            }else prompt+=raw[i];
        }
        return {prompt,unsigned(rounds),imported && !prompt.empty()};
    }
    void save(Db& d,const Text& owner,const Text& chat) const {
        Query(d,chat.empty()?"INSERT OR REPLACE INTO profile_context(owner,prompt,rounds,review) VALUES(?,?,?,?)":
                             "INSERT OR REPLACE INTO chat_context(chat,prompt,rounds,review) VALUES(?,?,?,?)",
              {chat.empty()?owner:chat,prompt,std::to_string(rounds),review?"1":"0"}).next();
    }
    void exportTo(Json& target) const {
        if(!prompt.empty() || rounds!=20)
            target["context"]={{"prompt",prompt},{"rounds",rounds}};
    }
    Json view() const {return {{"rounds",rounds},{"prompt",prompt},{"review",review}};}
};
}
