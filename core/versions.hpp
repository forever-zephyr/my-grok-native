#pragma once
#include "internal.hpp"

namespace native::detail {
struct ImportStats {
    size_t marks=0, versions=0, restored=0, omitted=0, bytes=0, skipped=0, skippedFolders=0;
    bool originals=false;
    Text summary() const;
};
void restoreVersions(Db&,const Text& turn,const Json& entry,ImportStats&);
void exportVersions(Db&,const Text& turn,Json& entry,bool originals,size_t& bytes);
void describeVersions(Db&,const Text& turn,Json& entry);
void copyVersions(Db&,const Text& from,const Text& to);
void selectVersion(Db&,const Json&);
Text recoveredFile(Db&,const Json&);
Json legacyBackup(const Text&,ImportStats&);
bool supportedName(const Text&);
Text encodeFile(const Text&);
}
