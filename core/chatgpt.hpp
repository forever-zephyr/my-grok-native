#pragma once
#include "internal.hpp"

namespace native::detail {
Text formEncode(const Text&);
Json loopback(const Text& url,const Text& state,const Sink& browser,const std::atomic_bool& cancel);
Text loginGPT(Db&,const Text&,const Json&,const Vault&,const Transport&,const Sink&,const std::atomic_bool&,Text&);
void connectGPT(Db&,const Text&,Request&,const Vault&,const Transport&,const std::atomic_bool&);
Json modelsGPT(Request,const Transport&,const std::atomic_bool&);
void logoutGPT(Db&,const Text&,const Vault&,const Transport&,const std::atomic_bool&,Text&);
Json exportChatGPTCredential(Db&,const Text&,const Vault&);
Text importChatGPTCredential(Db&,const Json&,const Vault&);
Json bundleGPTItem(Db&,const Text&,const Vault&);
Text importBundleGPTItem(Db&,const Json&,const Vault&,bool& created);
}
