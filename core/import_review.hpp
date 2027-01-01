#pragma once
#include "versions.hpp"

namespace native::detail {
// Reserve the same collision suffixes in the all-selected preview and the actual restore.
template<class Taken>
Text availableBackupName(const Text& name,Taken taken){
    Text candidate=name;
    for(size_t suffix=2;taken(candidate);++suffix){
        const Text tail=" ("+std::to_string(suffix)+")";
        size_t end=std::min(name.size(),size_t(96)-tail.size());
        while(end<name.size() && end>0 && (static_cast<unsigned char>(name[end])&0xc0)==0x80) --end;
        candidate=name.substr(0,end)+tail;
    }
    return candidate;
}
Text restore(Db&,const Json&,ImportStats&,std::vector<Text>&,const std::atomic_bool& cancel);

// Use the same file decoder for the legacy single-step protocol and both UI steps.
// The file can never supply options, a selection or a command.
struct ImportRequest {
    bool review=false, apply=false, originals=false;
    Json options;
    Text fingerprint;
    Json decode(const Text& command,ImportStats& stats);
    Json preview(Db&,const Json& file,const ImportStats&,const std::atomic_bool& cancel) const;
    void select(Db&,Json& file,const ImportStats&,const std::atomic_bool& cancel) const;
};
}
