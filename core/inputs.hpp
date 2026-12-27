#pragma once
#include "engine.hpp"
#include <vector>

namespace native::detail {
// A batch belongs to one request. Only IDs returned by this request can be
// deleted, and cleanup always uses the same account and proxy.
class Inputs {
    const Request& account;
    const Transport& transport;
    std::vector<Text> uploaded;
    bool cleaned=false;
public:
    Json info=Json::object();
    Inputs(const Request& request,const Transport& network):account(request),transport(network){}
    Inputs(const Inputs&)=delete;
    ~Inputs(){cleanup();}
    bool cleanup() noexcept;
    Json payload(const Json& command,const std::vector<Text>& files,Json history,
                 const Text& model,const Text& question,const std::atomic_bool& cancel);
};
void recordResponse(const Json& event,Json& info);
Json checkedInfo(const Json& info);
}
