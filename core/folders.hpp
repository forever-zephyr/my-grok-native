#pragma once
#include "internal.hpp"
#include <map>

namespace native::detail {
constexpr size_t MaxFolders=128;
using FolderMap=std::map<Text,Text>;
Text selectedFolder(Db&,const Text& owner);
Json folderList(Db&,const Text& owner);
void organize(Db&,const Text& owner,const Json&);
void exportFolders(Db&,const Text& owner,const Text& chat,Json& profile);
FolderMap importFolders(Db&,const Text& owner,const Json& profile);
void fileChat(Db&,const Text& chat,const Text& folder);
}
