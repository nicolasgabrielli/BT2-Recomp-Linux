// The updater's pure parts (host/release_check.h): GitHub's answer read, which builds offer a release, and the Ed25519
// check of a release's signature (RFC 8032's test vectors).
#include "host/release_check.h"
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

namespace {
void check(bool ok,const char* what) {if(!ok){std::cerr<<"Release check failed: "<<what<<'\n';std::exit(1);}}
std::vector<std::uint8_t> hex(std::string_view text) {
    std::vector<std::uint8_t> out;
    for(std::size_t i=0;i+1<text.size();i+=2)out.push_back(std::uint8_t(std::stoi(std::string(text.substr(i,2)),nullptr,16)));
    return out;
}
template<std::size_t N> std::array<std::uint8_t,N> fixed(std::string_view text) {
    std::array<std::uint8_t,N> out{};const auto bytes=hex(text);
    std::copy(bytes.begin(),bytes.end(),out.begin());return out;
}
}

int main() {
    // RFC 8032, 7.1, tests 1 (the empty message) and 2 (one byte, 0x72).
    const auto key1=fixed<32>("d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a");
    const auto sig1=fixed<64>("e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e065224901555fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b");
    const auto key2=fixed<32>("3d4017c3e843895a92b70aa74d1b7ebc9c982ccf2ec4968cc0cd55f12af4660c");
    const auto sig2=fixed<64>("92a009a9f0d4cab8720e820b5f642540a2b27b5416503f8fb3762223ebdb69da085ac1e43e15996e458f3613d0f11d8c387b2eaeb4302aeeb00d291612bb0c00");
    const std::vector<std::uint8_t> empty,one{0x72},other{0x73};
    check(release_check::signatureValid(empty,sig1,key1) && release_check::signatureValid(one,sig2,key2),"RFC 8032's signatures are valid");
    check(!release_check::signatureValid(other,sig2,key2),"a changed message is refused");
    check(!release_check::signatureValid(one,sig2,key1),"another key's signature is refused");
    auto broken=sig2;broken[10]^=1;
    check(!release_check::signatureValid(one,broken,key2),"a changed signature is refused");
    check(!release_check::keySet({}) && !release_check::signatureValid(one,sig2,{}),"no key: nothing is valid");

    // GitHub's answer for the newest release (shortened, as it writes it: escaped slashes, spaces after colons).
    const std::string answer=R"({"url":"https://api.github.com/repos/a/b/releases/1","tag_name": "v0.3.0-linux","name":"v0.3.0","assets":[
        {"name":"BT2-Recomp-v0.3.0-linux-x64.tar.gz.sig","browser_download_url":"https:\/\/github.com\/a\/b\/releases\/download\/v0.3.0-linux\/BT2-Recomp-v0.3.0-linux-x64.tar.gz.sig"},
        {"name":"BT2-Recomp-v0.3.0-linux-x64.tar.gz","browser_download_url":"https://github.com/a/b/releases/download/v0.3.0-linux/BT2-Recomp-v0.3.0-linux-x64.tar.gz"}]})";
    const auto latest=release_check::parseLatest(answer,"-linux-x64.tar.gz");
    check(latest && latest->tag=="v0.3.0-linux","the tag read");
    check(latest && latest->archive_url=="https://github.com/a/b/releases/download/v0.3.0-linux/BT2-Recomp-v0.3.0-linux-x64.tar.gz","the archive's address");
    check(latest && latest->signature_url==latest->archive_url+".sig","the signature's address, its slashes unescaped");
    check(!release_check::parseLatest(R"({"tag_name":"v1","assets":[{"browser_download_url":"https://x/BT2-Recomp-v1-linux-x64.tar.gz"}]})","-linux-x64.tar.gz"),
          "a release without a signature is not offered");
    check(!release_check::parseLatest(R"({"message":"Not Found"})","-linux-x64.tar.gz"),"no release");

    // Which builds offer a release: release builds (a tag), never a development build.
    check(release_check::offers("v0.3.0-linux","v0.3.1-linux") && !release_check::offers("v0.3.0-linux","v0.3.0-linux"),"a release offers another tag, not its own");
    check(!release_check::offers("v0.3.0-linux-12-g470eb6a","v0.3.1-linux") && !release_check::offers("470eb6a","v0.3.1-linux"),"development builds never update");
    check(!release_check::offers("v0.3.0-linux-dirty","v0.3.1-linux") && !release_check::offers("","v1"),"nor changed or unknown ones");
    std::cout<<"Release check tests passed\n";
    return 0;
}
