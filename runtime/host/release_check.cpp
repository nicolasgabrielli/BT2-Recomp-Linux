#include "host/release_check.h"
#include "monocypher-ed25519.h"
#include <algorithm>
#include <cctype>
#include <vector>

namespace release_check {
namespace {
// The JSON string starting at `at` (its opening quote), with the escapes GitHub writes in addresses and names undone.
std::optional<std::string> stringAt(std::string_view json,std::size_t at) {
    if(at>=json.size() || json[at]!='"')return std::nullopt;
    std::string out;
    for(std::size_t i=at+1;i<json.size();++i) {
        const char c=json[i];
        if(c=='"')return out;
        if(c=='\\') {
            if(++i>=json.size())return std::nullopt;
            const char e=json[i];
            if(e=='/' || e=='\\' || e=='"')out+=e;
            else if(e=='u')return std::nullopt; // Not in an address or a tag.
            else return std::nullopt;
        } else out+=c;
    }
    return std::nullopt;
}
// Every string value of `key` in the answer, in order.
std::vector<std::string> values(std::string_view json,std::string_view key) {
    std::vector<std::string> out;
    const std::string quoted="\""+std::string(key)+"\"";
    for(std::size_t at=json.find(quoted);at!=std::string_view::npos;at=json.find(quoted,at+quoted.size())) {
        std::size_t v=at+quoted.size();
        while(v<json.size() && (json[v]==' ' || json[v]=='\n' || json[v]=='\r' || json[v]=='\t'))++v;
        if(v>=json.size() || json[v]!=':')continue;
        ++v;
        while(v<json.size() && (json[v]==' ' || json[v]=='\n' || json[v]=='\r' || json[v]=='\t'))++v;
        if(const auto s=stringAt(json,v))out.push_back(*s);
    }
    return out;
}
}

std::optional<Release> parseLatest(std::string_view json,std::string_view suffix) {
    const auto tags=values(json,"tag_name");
    if(tags.empty() || tags.front().empty())return std::nullopt;
    Release release;release.tag=tags.front();
    for(const auto& url:values(json,"browser_download_url")) {
        if(url.ends_with(suffix))release.archive_url=url;
        if(url.ends_with(std::string(suffix)+".sig"))release.signature_url=url;
    }
    if(release.archive_url.empty() || release.signature_url.empty())return std::nullopt;
    return release;
}

bool offers(std::string_view current,std::string_view latest) {
    return !latest.empty() && current!=latest && releaseBuild(current);
}

bool releaseBuild(std::string_view current) {
    if(current.empty() || current.ends_with("-dirty"))return false;
    // A development build: "<tag>-<commits>-g<commit>", or a commit alone when no tag is reachable.
    const auto g=current.rfind("-g");
    if(g!=std::string_view::npos && g+2<current.size() && std::all_of(current.begin()+std::ptrdiff_t(g+2),current.end(),[](char c){return std::isxdigit(static_cast<unsigned char>(c));}))return false;
    if(current.size()>=7 && std::all_of(current.begin(),current.end(),[](char c){return std::isxdigit(static_cast<unsigned char>(c));}))return false;
    return true;
}

bool signatureValid(std::span<const std::uint8_t> message,const std::array<std::uint8_t,64>& signature,const std::array<std::uint8_t,32>& public_key) {
    return keySet(public_key) && crypto_ed25519_check(signature.data(),public_key.data(),message.data(),message.size())==0;
}

bool keySet(const std::array<std::uint8_t,32>& public_key) {
    return std::any_of(public_key.begin(),public_key.end(),[](std::uint8_t b){return b!=0;});
}
}
