#pragma once
// Force-included into GameNetworkingSockets when it is built against BoringSSL (cmake/GameEngineDependencies.cmake).
// BoringSSL has no CRYPTO_cleanup_all_ex_data, which OpenSSL 1.1 and later also made a no-op.
#if defined(__cplusplus)
#include <openssl/base.h>
#if defined(OPENSSL_IS_BORINGSSL) && !defined(CRYPTO_cleanup_all_ex_data)
#define CRYPTO_cleanup_all_ex_data() ((void)0)
#endif
#endif
