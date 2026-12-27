#include "internal.hpp"
#include <mbedtls/base64.h>
#include <mbedtls/entropy.h>
#include <mbedtls/gcm.h>
#include <mbedtls/pkcs5.h>
#include <mbedtls/platform_util.h>

namespace native::detail {
namespace {
using Byte=unsigned char;
constexpr size_t Salt=16, Nonce=12, Tag=16, Header=Salt+Nonce+Tag;
constexpr Byte domain[]="my-grok-native/backup/v1";
struct Cipher {
    mbedtls_gcm_context gcm{};
    Cipher(){mbedtls_gcm_init(&gcm);}
    ~Cipher(){mbedtls_gcm_free(&gcm);}
    void init(const Text& password,const Byte* salt){
        require(password.size()>=12 && password.size()<=256 && password.find_first_of("\r\n")==Text::npos,
                "备份密码须为 12 至 256 个 UTF-8 字节，不能换行");
        Byte key[32]{};
        int rc=mbedtls_pkcs5_pbkdf2_hmac_ext(MBEDTLS_MD_SHA256,
            reinterpret_cast<const Byte*>(password.data()),password.size(),salt,Salt,600000,sizeof(key),key);
        if(rc==0) rc=mbedtls_gcm_setkey(&gcm,MBEDTLS_CIPHER_ID_AES,key,256);
        mbedtls_platform_zeroize(key,sizeof(key));
        require(rc==0,"无法初始化备份加密");
    }
};
}
Json encryptBackup(const Json& backup,const Text& password){
    auto plain=backup.dump();
    require((plain.size()+Header+2)/3*4+128<=MaxFile,"加密后超过 16 MiB，请按账号或对话分别导出");
    std::vector<Byte> data(Header+plain.size());
    auto p=data.data();
    mbedtls_entropy_context entropy;
    mbedtls_entropy_init(&entropy);
    int rc=mbedtls_entropy_func(&entropy,p,Salt+Nonce);
    mbedtls_entropy_free(&entropy);
    require(rc==0,"系统随机数不可用");
    Cipher cipher;
    cipher.init(password,p);
    rc=mbedtls_gcm_crypt_and_tag(&cipher.gcm,MBEDTLS_GCM_ENCRYPT,plain.size(),p+Salt,Nonce,
        domain,sizeof(domain)-1,reinterpret_cast<const Byte*>(plain.data()),p+Header,Tag,p+Salt+Nonce);
    mbedtls_platform_zeroize(plain.data(),plain.size());
    require(rc==0,"备份加密失败");
    size_t n=0;
    Text body(4*((data.size()+2)/3)+1,'\0');
    require(mbedtls_base64_encode(reinterpret_cast<Byte*>(body.data()),body.size(),&n,p,data.size())==0);
    body.resize(n);
    return {{"format","my-grok-encrypted"},{"version",1},{"data",std::move(body)}};
}
Json decryptBackup(const Json& backup,const Text& password){
    require(backup.size()==3 && backup.at("version")==1 && backup.at("format")=="my-grok-encrypted",
            "加密备份版本无法识别");
    require(!password.empty(),"这是加密备份，请输入备份密码");
    auto& body=backup.at("data").get_ref<const Text&>();
    std::vector<Byte> data(body.size()/4*3+3);
    auto p=data.data();
    size_t n=0;
    require(mbedtls_base64_decode(p,data.size(),&n,reinterpret_cast<const Byte*>(body.data()),body.size())==0 && n>Header);
    Cipher cipher;
    cipher.init(password,p);
    Text plain(n-Header,'\0');
    require(mbedtls_gcm_auth_decrypt(&cipher.gcm,plain.size(),p+Salt,Nonce,domain,sizeof(domain)-1,
        p+Salt+Nonce,Tag,p+Header,reinterpret_cast<Byte*>(plain.data()))==0,"备份密码错误或文件已损坏");
    return parse(plain);
}
}
