#pragma once
#include "json.hpp"
#include <atomic>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

namespace native {
using Json = nlohmann::json;
using Text = std::string;
using Sink = std::function<void(const Text&)>;
using Vault = std::function<Text(bool seal, const Text& account, const Text& bytes)>;
enum class Service { Grok, ChatGPT, Token, Revoke, Keys };
struct Request {
    Service service=Service::Grok;
    Text key, proxy, body, proxyAuth;
    bool models = false, local = false;
    Text mime,filename,removeId;
    const Text* file=nullptr; // Borrowed only for the synchronous multipart request.
};
using Transport = std::function<void(const Request&, const Sink&, const std::atomic_bool&)>;
struct Error { Text message; bool retryable=false; bool expired=false; bool planLimit=false; };
void https(const Request&, const Sink&, const std::atomic_bool&);
constexpr size_t MaxAttachments = 8 * 1024 * 1024;
constexpr size_t MaxFile = 16 * 1024 * 1024;
Json richText(const Text& raw,Json* blocks=nullptr);

// The caller owns the seekable export, including its lifetime.
Json syncChatGPT(const Text& dbPath,const Text& owner,const Text& chat,FILE* file,const std::atomic_bool& cancel);

// Call serially on a worker. Only the cancel flag crosses threads.
Json run(const Text& dbPath, const Text& command, const Vault& vault,
         const Sink& delta, const std::atomic_bool& cancel, const Transport& send = https,
         const std::vector<Text>& files = {}, const Sink& browser = {});
}
