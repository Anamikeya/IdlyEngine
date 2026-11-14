//========= Copyright Valve LLC, All rights reserved. ========================
// GameEngine: GameNetworkingSockets d534c19's src/common/crypto_digest_opensslevp.cpp (BSD 3-clause, see LICENSE in
// that repository), changed only in GenerateHMAC256 so that it builds against BoringSSL. Used instead of the original
// by cmake/GameEngineDependencies.cmake when GNS uses BoringSSL.

#include "crypto.h"
#ifdef VALVE_CRYPTO_OPENSSL

#include <tier0/dbg.h>
#include <tier0/vprof.h>

#include "tier0/memdbgoff.h"
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include "tier0/memdbgon.h"

#if OPENSSL_VERSION_NUMBER < 0x10100000
inline void EVP_MD_CTX_free( EVP_MD_CTX *ctx )
{
	EVP_MD_CTX_destroy( ctx );
}
#endif

template < typename CTXType, void(*CleanupFunc)(CTXType)>
class EVPCTXPointer
{
	public:
		CTXType ctx;

		EVPCTXPointer() { this->ctx = NULL; }
		EVPCTXPointer(CTXType ctx) { this->ctx = ctx; }
		~EVPCTXPointer() { CleanupFunc(ctx); }
};

//-----------------------------------------------------------------------------
// Generate an MD5 hash
//-----------------------------------------------------------------------------
void CCrypto::GenerateMD5Digest( const void *pData, size_t cbData, MD5Digest_t *pOutputDigest )
{
	VPROF_BUDGET( "CCrypto::GenerateMD5Digest", VPROF_BUDGETGROUP_ENCRYPTION );
	Assert( pOutputDigest );

	// NOTE: this will crash if OpenSSL is compiled in FIPS mode,. but I think
	// we don't really care about that use case.

	EVPCTXPointer<EVP_MD_CTX *, EVP_MD_CTX_free> ctx(EVP_MD_CTX_create());
	unsigned int digest_len = sizeof(MD5Digest_t);
	VerifyFatal(ctx.ctx != NULL);
	VerifyFatal(EVP_DigestInit_ex(ctx.ctx, EVP_md5(), NULL) == 1);
	VerifyFatal(EVP_DigestUpdate(ctx.ctx, pData, cbData) == 1);
	VerifyFatal(EVP_DigestFinal(ctx.ctx, *pOutputDigest, &digest_len) == 1);
}

//-----------------------------------------------------------------------------
// Generate a SHA256 hash
//-----------------------------------------------------------------------------
void CCrypto::GenerateSHA256Digest( const void *pInput, size_t cbInput, SHA256Digest_t *pOutDigest )
{
	VPROF_BUDGET( "CCrypto::GenerateSHA256Digest", VPROF_BUDGETGROUP_ENCRYPTION );
	//Assert( pubInput );
	Assert( pOutDigest );

	EVPCTXPointer<EVP_MD_CTX *, EVP_MD_CTX_free> ctx(EVP_MD_CTX_create());

	unsigned int digest_len = sizeof(SHA256Digest_t);
	VerifyFatal(ctx.ctx != NULL);
	VerifyFatal(EVP_DigestInit_ex(ctx.ctx, EVP_sha256(), NULL) == 1);
	VerifyFatal(EVP_DigestUpdate(ctx.ctx, pInput, cbInput) == 1);
	VerifyFatal(EVP_DigestFinal(ctx.ctx, *pOutDigest, &digest_len) == 1);
}

//-----------------------------------------------------------------------------
// Purpose: Generate a keyed-hash MAC using SHA-256
//-----------------------------------------------------------------------------
void CCrypto::GenerateHMAC256( const uint8 *pubData, uint32 cubData, const uint8 *pubKey, uint32 cubKey, SHA256Digest_t *pOutputDigest )
{
	VPROF_BUDGET( "CCrypto::GenerateHMAC256", VPROF_BUDGETGROUP_ENCRYPTION );
	Assert( pubData );
	Assert( cubData > 0 );
	Assert( pubKey );
	Assert( cubKey > 0 );
	Assert( pOutputDigest );

	// GameEngine: BoringSSL has no EVP_PKEY_HMAC (MAC keys in EVP_PKEY); its one-shot HMAC() gives the same digest.
	unsigned int needed = sizeof(SHA256Digest_t);
	VerifyFatal(HMAC(EVP_sha256(), pubKey, cubKey, pubData, cubData, *pOutputDigest, &needed) != NULL);
	VerifyFatal(needed == sizeof(SHA256Digest_t));
}

//-----------------------------------------------------------------------------
// Purpose: Generate a keyed-hash MAC using SHA1
//-----------------------------------------------------------------------------
void CCrypto::GenerateHMAC( const uint8 *pubData, uint32 cubData, const uint8 *pubKey, uint32 cubKey, SHADigest_t *pOutputDigest )
{
	VPROF_BUDGET( "CCrypto::GenerateHMAC", VPROF_BUDGETGROUP_ENCRYPTION );
	Assert( pubData );
	Assert( cubData > 0 );
	Assert( pubKey );
	Assert( cubKey > 0 );
	Assert( pOutputDigest );

	unsigned int needed = (unsigned int)sizeof(SHADigest_t);
	HMAC( EVP_sha1(), pubKey, cubKey, pubData, cubData, (unsigned char*)pOutputDigest, &needed );
}

#endif // VALVE_CRYPTO_OPENSSL
