#include "Core.h"
#include "SSL.h"
#include "Errors.h"
#include "String_.h"
#include "Funcs.h"
#include "Platform.h"
#include <openssl/ssl.h>
#include <openssl/err.h>
#include <openssl/x509v3.h>

#define SSL_ERROR_SHIFT 0xB5510000
#define MIN_SANE_UNIX_TIME 1767225600ULL

typedef struct SSLContext {
	SSL* ssl;
	cc_socket socket;
	cc_result io;
} SSLContext;

static cc_bool verifyCertificates = true;
static SSL_CTX* sslCtx;
static BIO_METHOD* sockMethod;

static int BioRead(BIO* b, char* buf, int len) {
	SSLContext* ctx = (SSLContext*)BIO_get_data(b);
	cc_uint32 done = 0;
	ctx->io = Socket_Read(ctx->socket, (cc_uint8*)buf, (cc_uint32)len, &done);
	return ctx->io ? -1 : (int)done;
}

static int BioWrite(BIO* b, const char* buf, int len) {
	SSLContext* ctx = (SSLContext*)BIO_get_data(b);
	cc_uint32 done = 0;
	ctx->io = Socket_Write(ctx->socket, (const cc_uint8*)buf, (cc_uint32)len, &done);
	return (ctx->io || !done) ? -1 : (int)done;
}

static long BioCtrl(BIO* b, int cmd, long num, void* ptr) {
	return cmd == BIO_CTRL_FLUSH;
}

void SSLBackend_Init(cc_bool verifyCerts) {
	verifyCertificates = verifyCerts;
}

static cc_bool InitShared(void) {
	if (sslCtx) return true;
	sockMethod = BIO_meth_new(BIO_get_new_index() | BIO_TYPE_SOURCE_SINK, "ccsock");
	sslCtx     = SSL_CTX_new(TLS_client_method());
	if (!sockMethod || !sslCtx) return false;

	BIO_meth_set_read(sockMethod,  BioRead);
	BIO_meth_set_write(sockMethod, BioWrite);
	BIO_meth_set_ctrl(sockMethod,  BioCtrl);
	SSL_CTX_set_min_proto_version(sslCtx, TLS1_2_VERSION);
	SSL_CTX_set_options(sslCtx, SSL_OP_IGNORE_UNEXPECTED_EOF);
	SSL_CTX_load_verify_file(sslCtx, "/certs/ca-bundle.pem");
	return true;
}

cc_bool SSLBackend_DescribeError(cc_result res, cc_string* dst) {
	switch (res) {
	case SSL_ERROR_SHIFT | X509_V_ERR_CERT_HAS_EXPIRED:
	case SSL_ERROR_SHIFT | X509_V_ERR_CERT_NOT_YET_VALID:
		String_AppendConst(dst, "The website's SSL certificate is expired or not yet valid");
		return true;
	case SSL_ERROR_SHIFT | X509_V_ERR_UNABLE_TO_GET_ISSUER_CERT_LOCALLY:
	case SSL_ERROR_SHIFT | X509_V_ERR_DEPTH_ZERO_SELF_SIGNED_CERT:
	case SSL_ERROR_SHIFT | X509_V_ERR_SELF_SIGNED_CERT_IN_CHAIN:
		String_AppendConst(dst, "The website's SSL certificate was issued by an authority that is not trusted");
		return true;
	case SSL_ERROR_SHIFT | X509_V_ERR_HOSTNAME_MISMATCH:
		String_AppendConst(dst, "The website's SSL certificate does not match the requested host name");
		return true;
	}
	return false;
}

static cc_result Failure(SSLContext* ctx, int ret) {
	long verify;
	int err = SSL_get_error(ctx->ssl, ret);
	if (ctx->io) return ctx->io;
	if (err == SSL_ERROR_ZERO_RETURN) return ERR_END_OF_STREAM;

	verify = SSL_get_verify_result(ctx->ssl);
	if (verifyCertificates && verify != X509_V_OK) return SSL_ERROR_SHIFT | (verify & 0xFFFF);
	return SSL_ERR_CONTEXT_DEAD;
}

cc_result SSL_Init(cc_socket socket, const cc_string* host_, void** out_ctx) {
	SSLContext* ctx;
	BIO* bio;
	char host[NATIVE_STR_LEN];
	cc_uint64 cur;

	String_EncodeUtf8(host, host_);
	if (!InitShared()) return ERR_OUT_OF_MEMORY;
	ctx = (SSLContext*)Mem_TryAllocCleared(1, sizeof(SSLContext));
	if (!ctx) return ERR_OUT_OF_MEMORY;

	ctx->socket = socket;
	ctx->ssl    = SSL_new(sslCtx);
	bio         = BIO_new(sockMethod);
	if (!ctx->ssl || !bio) {
		BIO_free(bio);
		SSL_Free(ctx);
		return ERR_OUT_OF_MEMORY;
	}

	BIO_set_data(bio, ctx);
	BIO_set_init(bio, 1);
	SSL_set_bio(ctx->ssl, bio, bio);
	SSL_set_connect_state(ctx->ssl);
	SSL_set_verify(ctx->ssl, verifyCertificates ? SSL_VERIFY_PEER : SSL_VERIFY_NONE, NULL);
	if (!SSL_set_tlsext_host_name(ctx->ssl, host) || !SSL_set1_host(ctx->ssl, host)) {
		SSL_Free(ctx);
		return ERR_NOT_SUPPORTED;
	}

	cur = DateTime_CurrentUTC();
	if (cur < UNIX_EPOCH_SECONDS + MIN_SANE_UNIX_TIME) {
		X509_VERIFY_PARAM_set_time(SSL_get0_param(ctx->ssl), (time_t)MIN_SANE_UNIX_TIME);
	}
	if (String_CaselessEqualsConst(host_, "www.classicube.net")) {
		SSL_set_max_proto_version(ctx->ssl, TLS1_2_VERSION);
	}

	*out_ctx = ctx;
	return 0;
}

cc_result SSL_Read(void* ctx_, cc_uint8* data, cc_uint32 count, cc_uint32* read) {
	SSLContext* ctx = (SSLContext*)ctx_;
	cc_result res;
	int ret;

	*read   = 0;
	ctx->io = 0;
	ERR_clear_error();
	ret = SSL_read(ctx->ssl, data, (int)count);
	if (ret > 0) { *read = (cc_uint32)ret; return 0; }

	res = Failure(ctx, ret);
	return res == ERR_END_OF_STREAM ? 0 : res;
}

cc_result SSL_Write(void* ctx_, const cc_uint8* data, cc_uint32 count, cc_uint32* sent) {
	SSLContext* ctx = (SSLContext*)ctx_;
	int ret;

	*sent   = 0;
	ctx->io = 0;
	ERR_clear_error();
	ret = SSL_write(ctx->ssl, data, (int)count);
	if (ret > 0) { *sent = (cc_uint32)ret; return 0; }
	return Failure(ctx, ret);
}

cc_result SSL_Free(void* ctx_) {
	SSLContext* ctx = (SSLContext*)ctx_;
	if (!ctx) return 0;
	SSL_free(ctx->ssl);
	Mem_Free(ctx);
	return 0;
}
