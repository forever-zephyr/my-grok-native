#pragma once
#include "internal.hpp"
#include <map>

namespace native::detail {
constexpr size_t MaxFolders=128;
using FolderMap=std::map<Text,Text>;
Text selectedFolder(Db&,const Text& owner);
Json folderList(Db&,const Text& owner);
void organize(Db&,const Text& owner,const Json&);
void checkChatSelection(Db&,const Text& owner,const Json& ids);
void pinChats(Db&,const Text& owner,const Json& ids,bool enabled);
void exportFolders(Db&,const Text& owner,const Json& ids,Json& profile);
FolderMap importFolders(Db&,const Text& owner,const Json& profile);
void fileChat(Db&,const Text& chat,const Text& folder);
}
