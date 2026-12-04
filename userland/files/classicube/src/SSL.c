#include "Core.h"
#include "SSL.h"
#include "Errors.h"
#include "String_.h"
#include "Funcs.h"
#include "Platform.h"
#include <bearssl/bearssl.h>
#include "TrustAnchors.h"

#define SSL_ERROR_SHIFT 0xB5510000
#define UNIX_TO_BEARSSL_DAYS 719528
#define MIN_SANE_UNIX_TIME 1767225600ULL
#define FALLBACK_UNIX_TIME 1767225600ULL

typedef struct SSLContext {
	br_x509_minimal_context xc;
	br_ssl_client_context sc;
	cc_socket socket;
	int received;
	unsigned char iobuf[BR_SSL_BUFSIZE_BIDI];
} SSLContext;

static cc_bool verifyCertificates = true;
static const br_x509_class* baseVtable;
static br_x509_class verifierVtable;

static unsigned VerifierEndChain(const br_x509_class** ctx) {
	unsigned r = baseVtable->end_chain(ctx);
	if (r == BR_ERR_X509_NOT_TRUSTED && !verifyCertificates) return 0;
	return r;
}

void SSLBackend_Init(cc_bool verifyCerts) {
	verifyCertificates = verifyCerts;
	baseVtable = &br_x509_minimal_vtable;
	verifierVtable = br_x509_minimal_vtable;
	verifierVtable.end_chain = VerifierEndChain;
}

cc_bool SSLBackend_DescribeError(cc_result res, cc_string* dst) {
	switch (res) {
	case SSL_ERROR_SHIFT | BR_ERR_X509_EXPIRED:
		String_AppendConst(dst, "The website's SSL certificate is expired or not yet valid");
		return true;
	case SSL_ERROR_SHIFT | BR_ERR_X509_NOT_TRUSTED:
		String_AppendConst(dst, "The website's SSL certificate was issued by an authority that is not trusted");
		return true;
	case SSL_ERROR_SHIFT | BR_ERR_X509_BAD_SERVER_NAME:
		String_AppendConst(dst, "The website's SSL certificate does not match the requested host name");
		return true;
	}
	return false;
}

static void ApplyTime(SSLContext* ctx) {
	cc_uint64 cur = DateTime_CurrentUTC();
	cc_uint64 unixTime = cur > UNIX_EPOCH_SECONDS ? cur - UNIX_EPOCH_SECONDS : 0;
	if (unixTime < MIN_SANE_UNIX_TIME) unixTime = FALLBACK_UNIX_TIME;

	br_x509_minimal_set_time(&ctx->xc,
		(uint32_t)(unixTime / 86400) + UNIX_TO_BEARSSL_DAYS,
		(uint32_t)(unixTime % 86400));
}

static cc_result Pump(SSLContext* ctx) {
	br_ssl_engine_context* eng = &ctx->sc.eng;
	unsigned state = br_ssl_engine_current_state(eng);
	unsigned char* buf;
	size_t len;
	cc_uint32 done;
	cc_result res;
	int err;

	if (state & BR_SSL_CLOSED) {
		err = br_ssl_engine_last_error(eng);
		if (err == 0) return SSL_ERR_CONTEXT_DEAD;
		return SSL_ERROR_SHIFT | (err & 0xFFFF);
	}

	if (state & BR_SSL_SENDREC) {
		buf = br_ssl_engine_sendrec_buf(eng, &len);
		done = 0;
		if ((res = Socket_Write(ctx->socket, buf, (cc_uint32)len, &done))) return res;
		if (!done) return ERR_END_OF_STREAM;
		br_ssl_engine_sendrec_ack(eng, done);
		return 0;
	}

	if (state & BR_SSL_RECVREC) {
		buf = br_ssl_engine_recvrec_buf(eng, &len);
		done = 0;
		if ((res = Socket_Read(ctx->socket, buf, (cc_uint32)len, &done))) return res;
		if (!done) {
			br_ssl_engine_close(eng);
			return ctx->received ? ERR_END_OF_STREAM : SSL_ERR_CONTEXT_DEAD;
		}
		br_ssl_engine_recvrec_ack(eng, done);
	}
	return 0;
}

cc_result SSL_Init(cc_socket socket, const cc_string* host_, void** out_ctx) {
	SSLContext* ctx;
	char host[NATIVE_STR_LEN];
	unsigned char seed[32];

	String_EncodeUtf8(host, host_);
	ctx = (SSLContext*)Mem_TryAllocCleared(1, sizeof(SSLContext));
	if (!ctx) return ERR_OUT_OF_MEMORY;

	ctx->socket = socket;

	br_ssl_client_init_full(&ctx->sc, &ctx->xc, TAs, TAs_NUM);
	ApplyTime(ctx);
	ctx->xc.vtable = &verifierVtable;
	br_ssl_engine_set_x509(&ctx->sc.eng, &ctx->xc.vtable);

	if (Platform_GetEntropy(seed, sizeof(seed))) {
		Platform_LogConst("SSL: entropy unavailable");
		Mem_Free(ctx);
		return ERR_NOT_SUPPORTED;
	}
	br_ssl_engine_inject_entropy(&ctx->sc.eng, seed, sizeof(seed));

	br_ssl_engine_set_buffer(&ctx->sc.eng, ctx->iobuf, sizeof(ctx->iobuf), 1);
	if (!br_ssl_client_reset(&ctx->sc, host, 0)) {
		int err = br_ssl_engine_last_error(&ctx->sc.eng);
		Mem_Free(ctx);
		return SSL_ERROR_SHIFT | (err & 0xFFFF);
	}

	if (String_CaselessEqualsConst(host_, "www.classicube.net")) {
		br_ssl_engine_set_versions(&ctx->sc.eng, BR_TLS12, BR_TLS12);
	}

	*out_ctx = ctx;
	return 0;
}

cc_result SSL_Read(void* ctx_, cc_uint8* data, cc_uint32 count, cc_uint32* read) {
	SSLContext* ctx = (SSLContext*)ctx_;
	br_ssl_engine_context* eng = &ctx->sc.eng;
	cc_result res;
	unsigned char* buf;
	size_t len;

	*read = 0;
	for (;;) {
		if (br_ssl_engine_current_state(eng) & BR_SSL_RECVAPP) {
			buf = br_ssl_engine_recvapp_buf(eng, &len);
			if (len > count) len = count;
			memcpy(data, buf, len);
			br_ssl_engine_recvapp_ack(eng, len);
			ctx->received = true;
			*read = (cc_uint32)len;
			return 0;
		}
		if ((res = Pump(ctx))) {
			if (res == ERR_END_OF_STREAM && ctx->received) return 0;
			return res;
		}
	}
}

cc_result SSL_Write(void* ctx_, const cc_uint8* data, cc_uint32 count, cc_uint32* sent) {
	SSLContext* ctx = (SSLContext*)ctx_;
	br_ssl_engine_context* eng = &ctx->sc.eng;
	cc_result res;
	unsigned char* buf;
	size_t len;

	*sent = 0;
	ctx->received = false;
	for (;;) {
		if (br_ssl_engine_current_state(eng) & BR_SSL_SENDAPP) {
			buf = br_ssl_engine_sendapp_buf(eng, &len);
			if (len > count) len = count;
			memcpy(buf, data, len);
			br_ssl_engine_sendapp_ack(eng, len);
			br_ssl_engine_flush(eng, 0);
			*sent = (cc_uint32)len;
			return 0;
		}
		if ((res = Pump(ctx))) return res;
	}
}

cc_result SSL_Free(void* ctx_) {
	SSLContext* ctx = (SSLContext*)ctx_;
	if (!ctx) return 0;
	Mem_Free(ctx);
	return 0;
}
