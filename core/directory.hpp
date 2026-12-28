#pragma once
#include "internal.hpp"

namespace native::detail {
void updateLabels(Db&,const Json&);
Json proxyChanges(Db&,const Json&,const Vault&,bool apply);
Json importAccounts(Db&,const Json&,bool apply);
Json searchAll(Db&,const Json&,int,const std::atomic_bool&);
void selectAccount(Db&,const Text&);
}
