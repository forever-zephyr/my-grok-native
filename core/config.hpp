#pragma once
#include "internal.hpp"

namespace native::detail {
struct DavResponse {
    long status=0;
    Text etag,body;
};
DavResponse davRequest(const Json& options,const std::atomic_bool& cancel,
                       const Text& body={},const Text& match={});
Json configuration(Db&,const Text& owner={});
Text contentDigest(const Text& value);
void validateConfiguration(const Json& file);
const char* configurationConflict(Db&,const Text& id,const Profile&,const Text& type);
void applyConfiguration(Db&,const Json&);
Json syncDavHistory(Db&,Json,const std::atomic_bool&);
Json syncConfiguration(Db&,Json,const std::atomic_bool&,const Vault&);
}
