#pragma once
#include "github_ota.h"
#include <mbedtls/ecdsa.h>
#include <mbedtls/sha256.h>
#include <mbedtls/version.h>

namespace GithubOta {
class Sha256 {
    mbedtls_sha256_context ctx;
    bool good;
public:
    Sha256(const Sha256&) = delete;
    Sha256& operator=(const Sha256&) = delete;
    Sha256() {
        mbedtls_sha256_init(&ctx);
#if MBEDTLS_VERSION_MAJOR >= 3
        good = !mbedtls_sha256_starts(&ctx,0);
#else
        good = !mbedtls_sha256_starts_ret(&ctx,0);
#endif
    }
    ~Sha256() { mbedtls_sha256_free(&ctx); }
    bool add(const uint8_t* bytes, size_t len) {
#if MBEDTLS_VERSION_MAJOR >= 3
        return good = good && !mbedtls_sha256_update(&ctx,bytes,len);
#else
        return good = good && !mbedtls_sha256_update_ret(&ctx,bytes,len);
#endif
    }
    bool finish(uint8_t* bytes) {
#if MBEDTLS_VERSION_MAJOR >= 3
        return good && !mbedtls_sha256_finish(&ctx,bytes);
#else
        return good && !mbedtls_sha256_finish_ret(&ctx,bytes);
#endif
    }
};
inline string encode(const uint8_t* data,size_t length) {
    const char* digits="0123456789abcdef";
    string out;
    out.reserve(length*2);
    for(size_t i=0;i<length;i++) { out+=digits[data[i]>>4]; out+=digits[data[i]&15]; }
    return out;
}
inline bool authentic(const string& line,const Manifest& m,const string& pub) {
    if(!hex(pub,130) || pub.compare(0,2,"04") || !hex(m.signature,128) || line.size()<129) return false;
    auto nibble=[](char c){return c<='9'?c-'0':c-'a'+10;};
    uint8_t key[65], sig[64], digest[32];
    for(unsigned i=0;i<65;i++) key[i]=(nibble(pub[i*2])<<4)|nibble(pub[i*2+1]);
    for(unsigned i=0;i<64;i++) sig[i]=(nibble(m.signature[i*2])<<4)|nibble(m.signature[i*2+1]);
    Sha256 sha;
    if(!sha.add(reinterpret_cast<const uint8_t*>(line.data()),line.size()-129) || !sha.finish(digest)) return false;
    mbedtls_ecp_group group;
    mbedtls_ecp_point point;
    mbedtls_mpi r,s;
    mbedtls_ecp_group_init(&group); mbedtls_ecp_point_init(&point);
    mbedtls_mpi_init(&r); mbedtls_mpi_init(&s);
    const bool ok = !mbedtls_ecp_group_load(&group,MBEDTLS_ECP_DP_SECP256R1) &&
        !mbedtls_ecp_point_read_binary(&group,&point,key,sizeof(key)) &&
        !mbedtls_ecp_check_pubkey(&group,&point) && !mbedtls_mpi_read_binary(&r,sig,32) &&
        !mbedtls_mpi_read_binary(&s,sig+32,32) && !mbedtls_ecdsa_verify(&group,digest,32,&point,&r,&s);
    mbedtls_mpi_free(&r); mbedtls_mpi_free(&s); mbedtls_ecp_point_free(&point); mbedtls_ecp_group_free(&group);
    return ok;
}
} // namespace GithubOta
