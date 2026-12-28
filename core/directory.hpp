#pragma once
#include "internal.hpp"

namespace native::detail {
void updateLabels(Db&,const Json&);
void updateProxies(Db&,const Json&,const Vault&);
Json importAccounts(Db&,const Json&,bool apply);
Json searchAll(Db&,const Json&,int);
void selectAccount(Db&,const Text&);
}
