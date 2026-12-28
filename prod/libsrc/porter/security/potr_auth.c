/**
 *******************************************************************************
 *  @file           potr_auth.c
 *  @brief          OpenSSL の証明書検証、メモリ入出力、鍵導出を集約します。
 *******************************************************************************
 */
#include <assert.h>
#include <limits.h>
#include <string.h>
#include <time.h>
#include <cplat/base/macro.h>
#include <cplat/clock/utc_time.h>
#include <cplat/crt/stdio.h>
#include <cplat/crt/stdlib.h>
#include <cplat/crt/string.h>
#include <cplat/runtime/memory_lock.h>
#include <openssl/ssl.h>
#include <openssl/x509.h>
#include <openssl/x509_vfy.h>
#include <openssl/x509v3.h>
#include <openssl/pem.h>
#include <openssl/bio.h>
#include <openssl/err.h>
#include <porter/porter_result.h>
#include <porter/security/potr_auth.h>

/** OpenSSL の失敗の理由を付けた失敗の理由を格納するバッファーの大きさ [byte]。 */
#define POTR_AUTH_FAILURE_TEXT_SIZE 128U

static_assert(POTR_AUTH_FAILURE_TEXT_SIZE >= 2U, "porter: POTR_AUTH_FAILURE_TEXT_SIZE too small");

/*
 * X509_cmp_current_time() の戻り値の分類。日時が現在時刻より前の場合は X509_CMP_TIME_BEFORE、
 * 後の場合は X509_CMP_TIME_AFTER を返す (0 は日時の形式エラー)。
 */
#define X509_CMP_TIME_BEFORE (-1)
#define X509_CMP_TIME_AFTER  1

/*
 * TLS 1.3 の Certificate メッセージで、証明書のほかに付く長さの欄の大きさ [byte]。
 * 一覧の全体には、certificate_request_context の長さ (1 [byte]) と certificate_list の長さ (3 [byte]) が付く。
 * 証明書 1 つには、cert_data の長さ (3 [byte]) と extensions の長さ (2 [byte]) が付く。
 * see: https://www.rfc-editor.org/rfc/rfc8446#section-4.4.2
 */
#define CERTIFICATE_LIST_OVERHEAD_SIZE  4U
#define CERTIFICATE_ENTRY_OVERHEAD_SIZE 5U

/** 失効リストの次回の更新予定までの残りが、この時間より短い場合は警告する [s]。 */
#define REVOCATION_WARNING_SEC (24 * 60 * 60)

struct potr_internal_auth_credentials
{
    SSL_CTX *context;
    X509 **pinned_certs;
    char **peer_names;
    size_t pinned_cert_count;
    size_t peer_name_count;
    potr_internal_auth_transport transport;
    int has_ca;
    char *crl_file;               /**< 読み直しに使う失効リストのパス (所有コピー)。失効リストを使わない場合は NULL。 */
    ASN1_TIME *crl_next_update;   /**< 失効リストの次回の更新予定のうち、最も早い日時。予定がない場合は NULL。 */
    uint64_t revocation_revision; /**< 失効リストを入れ替えた回数。 */
};

/** 読み直した失効リストと、それを使う証明書ストアです。 */
struct potr_internal_auth_revocations
{
    X509_STORE *store;
    ASN1_TIME *next_update;
};

struct potr_internal_auth_session
{
    SSL *connection;
    BIO *input;
    BIO *output;
    const potr_internal_auth_credentials *credentials;
    const char *failure_reason;
    size_t max_record_size;
    potr_internal_auth_state state;
    int padding;
    uint64_t verified_revision; /**< 相手の証明書を検証したときの、credentials の revocation_revision。 */
    char *expected_peer_name;   /**< セッション個別の期待証明書名 (所有コピー、省略時は NULL)。 */

    /** OpenSSL の失敗の理由を付けた失敗の理由。failure_reason が指す場合があります。 */
    char failure_text[POTR_AUTH_FAILURE_TEXT_SIZE];
};

/** 認証ファイルを読み取るチャンクの大きさ [byte]。 */
#define POTR_AUTH_FILE_CHUNK_SIZE 4096U

/** PEM ブロック検査で保持する行頭の長さの上限 [byte]。終端 NUL を含まない。 */
#define POTR_AUTH_PEM_LINE_HEAD_MAX_LEN 128U

/** PEM ブロック検査で保持する行頭の容量 [byte] (終端 NUL を含む)。 */
#define POTR_AUTH_PEM_LINE_HEAD_SIZE (POTR_AUTH_PEM_LINE_HEAD_MAX_LEN + 1U)

/** PEM ブロックのラベル名の長さの上限 [byte]。終端 NUL を含まない。 */
#define POTR_AUTH_PEM_LABEL_MAX_LEN 64U

/** PEM ブロックのラベル名の容量 [byte] (終端 NUL を含む)。 */
#define POTR_AUTH_PEM_LABEL_SIZE (POTR_AUTH_PEM_LABEL_MAX_LEN + 1U)

static_assert(POTR_AUTH_PEM_LINE_HEAD_MAX_LEN == 128U && POTR_AUTH_PEM_LINE_HEAD_SIZE == 129U,
              "porter: PEM line head must keep 128 bytes and a terminating NUL");
static_assert(POTR_AUTH_PEM_LABEL_MAX_LEN == 64U && POTR_AUTH_PEM_LABEL_SIZE == 65U,
              "porter: PEM label must keep 64 bytes and a terminating NUL");
static_assert(POTR_AUTH_FILE_CHUNK_SIZE > 0U && POTR_AUTH_FILE_CHUNK_SIZE <= (size_t)INT_MAX,
              "porter: POTR_AUTH_FILE_CHUNK_SIZE must fit in int for BIO_write");

static const char *const kCertPemLabels[] = {"CERTIFICATE", "X509 CERTIFICATE"};
static const char *const kKeyPemLabels[] = {"PRIVATE KEY",          "RSA PRIVATE KEY", "EC PRIVATE KEY",
                                            "DSA PRIVATE KEY",      "SM2 PRIVATE KEY", "ANY PRIVATE KEY",
                                            "ENCRYPTED PRIVATE KEY"};
static const char *const kCrlPemLabels[] = {"X509 CRL"};

typedef struct potr_pem_scanner
{
    const char *const *allowed_labels;
    size_t allowed_label_count;
    size_t line_len;
    size_t current_label_len;
    size_t block_count;
    size_t total_size;
    int in_block;
    int has_body_char;
    int line_has_non_ws;
    int line_truncated;
    int invalid;
    int pad; /**< 明示的アラインメントです。0 を指定します。 */

    char current_label[POTR_AUTH_PEM_LABEL_SIZE];
    char line_buf[POTR_AUTH_PEM_LINE_HEAD_SIZE];
    char tail_pad[6]; /**< 明示的アラインメントです。0 を指定します。 */
} potr_pem_scanner;

static int reject_password(char *buffer, int size, int writing, void *userdata);
static int valid_string(const char *text);
static int validate_config(const potr_internal_auth_config *config);
static int is_internal_openssl_error(unsigned long error, int lib, int reason);
static int is_config_openssl_lib(int lib);
static int classify_openssl_error_queue(void);
static int classify_openssl_alloc_error_queue(void);
static int classify_openssl_bio_write_error_queue(void);
static int classify_pem_loop_eof(size_t loaded, size_t expected_blocks);
static void pem_scanner_init(potr_pem_scanner *scanner, const char *const *allowed_labels, size_t allowed_label_count);
static int match_allowed_pem_label(const char *label, size_t label_len, const char *const *allowed_labels,
                                   size_t allowed_label_count);
static void pem_scanner_finish_line(potr_pem_scanner *scanner);
static void pem_scanner_feed_chunk(potr_pem_scanner *scanner, const unsigned char *chunk, size_t size);
static int load_file_to_secmem_bio(const char *path, const char *const *allowed_labels, size_t allowed_label_count,
                                   size_t min_blocks, size_t max_blocks, BIO **bio_out, size_t *block_count_out);
static int load_pinned_certificate(const char *path, X509 **certificate_out);
static int copy_trust_config(potr_internal_auth_credentials *credentials, const potr_internal_auth_config *config);
static int load_cert_chain(SSL_CTX *context, const char *path);
static int add_certificate_size(X509 *certificate, size_t *count, size_t *size);
static int add_certificate_sizes(STACK_OF(X509) * certificates, size_t *count, size_t *size);
static int load_private_key(SSL_CTX *context, const char *path);
static int load_ca_certificates(SSL_CTX *context, const char *path);
static int load_revocations(X509_STORE *store, const char *path, ASN1_TIME **next_update_out);
static int keep_earliest_time(ASN1_TIME **earliest, const ASN1_TIME *candidate);
static int copy_trusted_certificates(X509_STORE *destination, X509_STORE *source);
static int matches_peer_name(const potr_internal_auth_credentials *credentials,
                             const potr_internal_auth_session *session, X509 *certificate);
static const char *verification_reason(const int error);
static int verify_certificate(X509_STORE_CTX *store, void *userdata);
static int check_peer_certificate(potr_internal_auth_session *session, X509_STORE_CTX *store);
static int configure_context(potr_internal_auth_credentials *credentials, const potr_internal_auth_config *config);
static void fail_session(potr_internal_auth_session *session, const char *reason);
static void fail_session_with_detail(potr_internal_auth_session *session, const char *reason,
                                     const unsigned long detail);
static void advance_handshake(potr_internal_auth_session *session, const int established_input);

/* Doxygen コメントは、宣言に記載 */

int potr_internal_auth_credentials_create(const potr_internal_auth_config *config,
                                          const potr_internal_auth_transport transport,
                                          potr_internal_auth_credentials **credentials_out)
{
    potr_internal_auth_credentials *credentials;
    int ret;

    if (credentials_out == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    *credentials_out = NULL;

    if (transport != POTR_INTERNAL_AUTH_TRANSPORT_DATAGRAM && transport != POTR_INTERNAL_AUTH_TRANSPORT_STREAM)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    ret = validate_config(config);
    if (ret != POTR_OK)
    {
        return ret;
    }

    credentials = (potr_internal_auth_credentials *)cplat_calloc(1U, sizeof(*credentials));
    if (credentials == NULL)
    {
        return POTR_ERR_OUT_OF_MEMORY;
    }

    credentials->transport = transport;
    ERR_clear_error();

    if (transport == POTR_INTERNAL_AUTH_TRANSPORT_DATAGRAM)
    {
        credentials->context = SSL_CTX_new(DTLS_method());
    }
    else
    {
        credentials->context = SSL_CTX_new(TLS_method());
    }

    if (credentials->context == NULL)
    {
        potr_internal_auth_credentials_dispose(credentials);
        return POTR_ERR_OUT_OF_MEMORY;
    }

    ret = configure_context(credentials, config);
    if (ret == POTR_OK)
    {
        ret = copy_trust_config(credentials, config);
    }

    if (ret != POTR_OK)
    {
        potr_internal_auth_credentials_dispose(credentials);
        return ret;
    }

    *credentials_out = credentials;

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_auth_credentials_dispose(potr_internal_auth_credentials *credentials)
{
    if (credentials == NULL)
    {
        return;
    }

    for (size_t i = 0; i < credentials->pinned_cert_count; ++i)
    {
        X509_free(credentials->pinned_certs[i]);
    }

    for (size_t i = 0; i < credentials->peer_name_count; ++i)
    {
        cplat_free(credentials->peer_names[i]);
    }

    cplat_free(credentials->pinned_certs);
    cplat_free(credentials->peer_names);
    cplat_free(credentials->crl_file);
    ASN1_TIME_free(credentials->crl_next_update);
    SSL_CTX_free(credentials->context);
    cplat_secure_zero(credentials, sizeof(*credentials));
    cplat_free(credentials);
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_auth_credentials_measure_certificate_list(const potr_internal_auth_credentials *credentials,
                                                            size_t *count_out, size_t *size_out)
{
    X509 *certificate;
    STACK_OF(X509) *extra_certificates = NULL;
    X509_STORE_CTX *store = NULL;
    size_t count = 0U;
    size_t size = CERTIFICATE_LIST_OVERHEAD_SIZE;
    int ret;

    if (count_out != NULL)
    {
        *count_out = 0U;
    }

    if (size_out != NULL)
    {
        *size_out = 0U;
    }

    if (credentials == NULL || count_out == NULL || size_out == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    ERR_clear_error();
    certificate = SSL_CTX_get0_certificate(credentials->context);

    /* 戻り値は常に 1 で、追加の証明書がない場合は NULL を格納する。
     * see: https://docs.openssl.org/3.5/man3/SSL_CTX_add_extra_chain_cert/ */
    (void)SSL_CTX_get_extra_chain_certs_only(credentials->context, &extra_certificates);

    if (extra_certificates != NULL)
    {
        /* cert_file に証明書が 2 つ以上ある場合、OpenSSL は cert_file の証明書だけを送る。 */
        ret = add_certificate_size(certificate, &count, &size);
        if (ret == POTR_OK)
        {
            ret = add_certificate_sizes(extra_certificates, &count, &size);
        }
    }
    else
    {
        /*
         * cert_file の証明書が 1 つの場合、OpenSSL は送るときに、ca_file の証明書から発行元をたどって一覧を組み立てる。
         * cert_file が小さくても一覧が上限を超えることがあるため、同じ手順で組み立てて数える。
         * 自端の証明書の検証が目的ではなく、組み立てられた範囲を送るため、X509_verify_cert の戻り値は破棄する。
         * see: https://docs.openssl.org/3.5/man3/SSL_CTX_set_mode/ (SSL_MODE_NO_AUTO_CHAIN)
         * see: https://github.com/openssl/openssl/blob/openssl-3.5/ssl/statem/statem_lib.c (ssl_add_cert_chain)
         */
        store = X509_STORE_CTX_new();
        if (store == NULL ||
            X509_STORE_CTX_init(store, SSL_CTX_get_cert_store(credentials->context), certificate, NULL) != 1)
        {
            ret = POTR_ERR_OUT_OF_MEMORY;
        }
        else
        {
            (void)X509_verify_cert(store);
            ret = add_certificate_sizes(X509_STORE_CTX_get0_chain(store), &count, &size);
        }

        X509_STORE_CTX_free(store);
    }

    ERR_clear_error();

    if (ret != POTR_OK)
    {
        return ret;
    }

    *count_out = count;
    *size_out = size;

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_auth_revocations_load(const potr_internal_auth_credentials *credentials,
                                        potr_internal_auth_revocations **revocations_out)
{
    potr_internal_auth_revocations *revocations;
    int ret;

    if (revocations_out == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    *revocations_out = NULL;

    if (credentials == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    if (credentials->crl_file == NULL)
    {
        return POTR_OK;
    }

    revocations = (potr_internal_auth_revocations *)cplat_calloc(1U, sizeof(*revocations));
    if (revocations == NULL)
    {
        return POTR_ERR_OUT_OF_MEMORY;
    }

    revocations->store = X509_STORE_new();
    if (revocations->store == NULL)
    {
        potr_internal_auth_revocations_dispose(revocations);
        return POTR_ERR_OUT_OF_MEMORY;
    }

    ret = copy_trusted_certificates(revocations->store, SSL_CTX_get_cert_store(credentials->context));
    if (ret == POTR_OK)
    {
        ret = load_revocations(revocations->store, credentials->crl_file, &revocations->next_update);
    }

    if (ret != POTR_OK)
    {
        potr_internal_auth_revocations_dispose(revocations);
        return ret;
    }

    *revocations_out = revocations;

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_auth_revocations_dispose(potr_internal_auth_revocations *revocations)
{
    if (revocations == NULL)
    {
        return;
    }

    X509_STORE_free(revocations->store);
    ASN1_TIME_free(revocations->next_update);
    cplat_free(revocations);
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_auth_credentials_apply_revocations(potr_internal_auth_credentials *credentials,
                                                      potr_internal_auth_revocations *revocations)
{
    if (credentials == NULL || revocations == NULL)
    {
        return;
    }

    /* SSL_CTX は store の所有権を受け取り、それまでの store を解放する。
     * see: https://docs.openssl.org/3.5/man3/SSL_CTX_set_cert_store/ */
    SSL_CTX_set_cert_store(credentials->context, revocations->store);
    ASN1_TIME_free(credentials->crl_next_update);
    credentials->crl_next_update = revocations->next_update;
    credentials->revocation_revision++;
    cplat_free(revocations);
}

/* Doxygen コメントは、宣言に記載 */

potr_internal_auth_revocation_state
potr_internal_auth_credentials_get_revocation_state(const potr_internal_auth_credentials *credentials)
{
    cplat_utc_time now;
    time_t warning_limit;

    if (credentials == NULL || credentials->crl_next_update == NULL)
    {
        return POTR_INTERNAL_AUTH_REVOCATION_STATE_NO_LIMIT;
    }

    /* 比較関数の 0 は日時の形式エラーであり、検証も失敗するため、更新予定を過ぎたものとして扱う。
     * see: https://docs.openssl.org/3.5/man3/X509_cmp_time/ */
    if (X509_cmp_current_time(credentials->crl_next_update) != X509_CMP_TIME_AFTER)
    {
        return POTR_INTERNAL_AUTH_REVOCATION_STATE_EXPIRED;
    }

    if (cplat_utc_time_now(&now) == CPLAT_OK)
    {
        /* 比較関数は同時刻も「前」とするため、残りがちょうど 24 時間の場合を警告に含めないよう、1 秒前と比べる。 */
        warning_limit = (time_t)(now.tv_sec + REVOCATION_WARNING_SEC - 1);

        if (X509_cmp_time(credentials->crl_next_update, &warning_limit) != X509_CMP_TIME_AFTER)
        {
            return POTR_INTERNAL_AUTH_REVOCATION_STATE_EXPIRING;
        }
    }

    return POTR_INTERNAL_AUTH_REVOCATION_STATE_CURRENT;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_auth_session_create(const potr_internal_auth_credentials *credentials,
                                      const potr_internal_auth_role role, const size_t max_record_size,
                                      potr_internal_auth_session **session_out)
{
    potr_internal_auth_session *session;
    const BIO_METHOD *method;

    if (session_out == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    *session_out = NULL;

    if (credentials == NULL || (role != POTR_INTERNAL_AUTH_ROLE_CLIENT && role != POTR_INTERNAL_AUTH_ROLE_SERVER) ||
        max_record_size == 0U || max_record_size > (size_t)INT_MAX)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    session = (potr_internal_auth_session *)cplat_calloc(1U, sizeof(*session));
    if (session == NULL)
    {
        return POTR_ERR_OUT_OF_MEMORY;
    }

    session->credentials = credentials;
    session->max_record_size = max_record_size;
    session->state = POTR_INTERNAL_AUTH_STATE_IN_PROGRESS;
    session->failure_reason = "";
    session->connection = SSL_new(credentials->context);
    if (session->connection == NULL)
    {
        potr_internal_auth_session_dispose(session);
        return POTR_ERR_OUT_OF_MEMORY;
    }

    method = BIO_s_mem();

    if (credentials->transport == POTR_INTERNAL_AUTH_TRANSPORT_DATAGRAM)
    {
        method = BIO_s_dgram_mem();
    }

    session->input = BIO_new(method);
    session->output = BIO_new(method);
    if (session->input == NULL || session->output == NULL)
    {
        /*
         * メモリ BIO の確保の失敗の後始末であり、すでに POTR_ERR_OUT_OF_MEMORY を返す経路のため (NULL を渡した場合も 0 を返す)、
         * この 2 つの BIO_free の戻り値は明示的に破棄する。
         * see: https://docs.openssl.org/3.5/man3/BIO_new/
         */
        (void)BIO_free(session->input);
        (void)BIO_free(session->output);
        SSL_free(session->connection);
        cplat_free(session);
        return POTR_ERR_OUT_OF_MEMORY;
    }

    /* 異なる 2 つの BIO の所有権を SSL に移す。session 内のポインターは以後借用する。
     * see: https://docs.openssl.org/3.5/man3/SSL_set_bio/ */
    SSL_set_bio(session->connection, session->input, session->output);

    if (SSL_set_app_data(session->connection, session) != 1)
    {
        potr_internal_auth_session_dispose(session);
        return POTR_ERR_UNKNOWN;
    }

    if (credentials->transport == POTR_INTERNAL_AUTH_TRANSPORT_DATAGRAM)
    {
        /* SSL_set_mtu は IP/UDP ヘッダーを含まない DTLS の MTU を指定する。
         * OS の MTU 探索を禁止し、メモリ BIO が書き込みごとのデータグラム境界を保持する。
         * SSL_set_options の戻り値は設定後のオプションのビット集合であり、失敗を表さないため、戻り値は明示的に破棄する。
         * see: https://docs.openssl.org/3.5/man3/SSL_CTX_set_options/
         * see: https://docs.openssl.org/3.5/man3/BIO_s_mem/ */
        (void)SSL_set_options(session->connection, SSL_OP_NO_QUERY_MTU);

        if (SSL_set_mtu(session->connection, (long)max_record_size) <= 0)
        {
            potr_internal_auth_session_dispose(session);
            return POTR_ERR_INVALID_ARGUMENT;
        }
    }

    if (role == POTR_INTERNAL_AUTH_ROLE_CLIENT)
    {
        SSL_set_connect_state(session->connection);
    }
    else
    {
        SSL_set_accept_state(session->connection);
    }

    *session_out = session;

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_auth_session_dispose(potr_internal_auth_session *session)
{
    if (session == NULL)
    {
        return;
    }

    SSL_free(session->connection);
    cplat_free(session->expected_peer_name);
    cplat_secure_zero(session, sizeof(*session));
    cplat_free(session);
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_auth_session_set_expected_peer_name(potr_internal_auth_session *session, const char *name)
{
    if (session == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    cplat_free(session->expected_peer_name);
    session->expected_peer_name = NULL;

    if (name == NULL || name[0] == '\0')
    {
        return POTR_OK;
    }

    {
        size_t len = strlen(name);
        char *copy = (char *)cplat_malloc(len + 1U);

        if (copy == NULL)
        {
            return POTR_ERR_OUT_OF_MEMORY;
        }

        memcpy(copy, name, len + 1U);
        session->expected_peer_name = copy;
    }

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_auth_session_reverify(potr_internal_auth_session *session)
{
    X509_STORE_CTX *store;
    X509 *certificate;
    const char *purpose = "ssl_server";
    int ret = POTR_ERR_OUT_OF_MEMORY;

    if (session == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    certificate = SSL_get0_peer_certificate(session->connection);
    if (certificate == NULL)
    {
        return POTR_ERR_UNSUPPORTED;
    }

    if (SSL_is_server(session->connection))
    {
        purpose = "ssl_client";
    }

    ERR_clear_error();
    store = X509_STORE_CTX_new();

    /*
     * OpenSSL がハンドシェイクで行う証明書の検証と、同じ用途、セキュリティ レベル、パラメーターを使う。
     * see: https://github.com/openssl/openssl/blob/openssl-3.5/ssl/ssl_cert.c (ssl_verify_internal)
     * see: https://docs.openssl.org/3.5/man3/X509_STORE_CTX_new/
     */
    if (store != NULL && X509_STORE_CTX_init(store, SSL_CTX_get_cert_store(session->credentials->context), certificate,
                                             SSL_get_peer_cert_chain(session->connection)) == 1)
    {
        X509_VERIFY_PARAM *parameters = X509_STORE_CTX_get0_param(store);

        X509_VERIFY_PARAM_set_auth_level(parameters, SSL_get_security_level(session->connection));

        if (X509_STORE_CTX_set_default(store, purpose) == 1 &&
            X509_VERIFY_PARAM_set1(parameters, SSL_get0_param(session->connection)) == 1)
        {
            ret = POTR_OK;

            if (check_peer_certificate(session, store) != 1)
            {
                fail_session(session, "peer certificate rejected");
                ret = POTR_ERR_PROTOCOL;
            }
        }
    }

    X509_STORE_CTX_free(store);
    ERR_clear_error();

    return ret;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_auth_session_receive(potr_internal_auth_session *session, const uint8_t *in, const size_t in_size,
                                       potr_internal_auth_state *state_out)
{
    if (session == NULL || state_out == NULL || (in == NULL && in_size != 0U) || in_size > (size_t)INT_MAX)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    *state_out = session->state;

    if (session->state == POTR_INTERNAL_AUTH_STATE_FAILED)
    {
        return POTR_OK;
    }

    if (in_size != 0U && BIO_write(session->input, in, (int)in_size) != (int)in_size)
    {
        fail_session(session, "handshake input failed");
        *state_out = session->state;
        return POTR_ERR_IO;
    }

    if (session->state != POTR_INTERNAL_AUTH_STATE_ESTABLISHED || in_size != 0U)
    {
        advance_handshake(session, session->state == POTR_INTERNAL_AUTH_STATE_ESTABLISHED);
    }

    *state_out = session->state;

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_auth_session_take_output(potr_internal_auth_session *session, uint8_t *out, const size_t out_capacity,
                                           size_t *out_size_out)
{
    size_t size;
    int ret;

    if (out_size_out == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    *out_size_out = 0;

    if (session == NULL || out == NULL || out_capacity == 0U)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    size = BIO_ctrl_pending(session->output);
    if (size == 0U)
    {
        return POTR_OK;
    }

    if (session->credentials->transport == POTR_INTERNAL_AUTH_TRANSPORT_DATAGRAM)
    {
        /* datagram BIO の pending は先頭 1 データグラムの長さを返す。
         * 小さい容量で読み出すと残りが捨てられるため、先に全長を検査する。
         * see: https://docs.openssl.org/3.5/man3/BIO_s_mem/
         * see: https://docs.openssl.org/3.5/man3/BIO_s_dgram_pair/ */
        if (size > session->max_record_size)
        {
            fail_session(session, "datagram exceeds maximum record size");
            return POTR_ERR_PROTOCOL;
        }

        if (size > out_capacity)
        {
            return POTR_ERR_INVALID_ARGUMENT;
        }
    }
    else
    {
        if (size > session->max_record_size)
        {
            size = session->max_record_size;
        }

        if (size > out_capacity)
        {
            size = out_capacity;
        }
    }

    ret = BIO_read(session->output, out, (int)size);
    if (ret <= 0)
    {
        fail_session(session, "handshake output failed");
        return POTR_ERR_IO;
    }

    *out_size_out = (size_t)ret;

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_auth_session_get_timeout(potr_internal_auth_session *session, int *has_timeout_out,
                                           cplat_timespan *timeout_out)
{
    struct timeval timeout = {0};
    int infinite;

    if (session == NULL || has_timeout_out == NULL || timeout_out == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    *has_timeout_out = 0;
    *timeout_out = cplat_timespan_zero();

    if (session->credentials->transport == POTR_INTERNAL_AUTH_TRANSPORT_STREAM ||
        session->state == POTR_INTERNAL_AUTH_STATE_FAILED)
    {
        return POTR_OK;
    }

    /* timeval の定義は ssl.h が e_ostime.h 経由で提供する。実時間の既定時計を変更しない。
     * see: https://docs.openssl.org/3.5/man3/SSL_get_event_timeout/ */
    if (SSL_get_event_timeout(session->connection, &timeout, &infinite) != 1)
    {
        return POTR_ERR_UNKNOWN;
    }

    if (infinite)
    {
        return POTR_OK;
    }

    if (timeout.tv_sec < 0 || timeout.tv_usec < 0 || timeout.tv_usec >= 1000000L)
    {
        return POTR_ERR_UNKNOWN;
    }

    if (cplat_timespan_from_parts((int64_t)timeout.tv_sec, (int64_t)timeout.tv_usec * 1000, timeout_out) != CPLAT_OK)
    {
        *timeout_out = cplat_timespan_zero();
        return POTR_ERR_UNKNOWN;
    }

    *has_timeout_out = 1;

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_auth_session_handle_timeout(potr_internal_auth_session *session, potr_internal_auth_state *state_out)
{
    if (session == NULL || state_out == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    /* DTLSv1_handle_timeout は再送なしが 0、再送ありが正値、失敗が負値。
     * see: https://docs.openssl.org/3.5/man3/DTLSv1_handle_timeout/ */
    if (session->credentials->transport == POTR_INTERNAL_AUTH_TRANSPORT_DATAGRAM &&
        session->state != POTR_INTERNAL_AUTH_STATE_FAILED && DTLSv1_handle_timeout(session->connection) < 0)
    {
        fail_session(session, "DTLS retransmission failed");
    }

    *state_out = session->state;

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_auth_session_export_keys(potr_internal_auth_session *session, const uint8_t *context,
                                           const size_t context_size,
                                           uint8_t client_to_server_key[POTR_CRYPTO_KEY_SIZE],
                                           uint8_t server_to_client_key[POTR_CRYPTO_KEY_SIZE])
{
    static const char label[] = "EXPORTER-porter-v2";
    uint8_t material[POTR_CRYPTO_KEY_SIZE * 2U] = {0};
    int ret;

    if (session == NULL || (context == NULL && context_size != 0U) || client_to_server_key == NULL ||
        server_to_client_key == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    if (session->state != POTR_INTERNAL_AUTH_STATE_ESTABLISHED)
    {
        return POTR_ERR_UNSUPPORTED;
    }

    /* 空の文脈にも use_context=1 を指定し、DTLS 1.2 の「文脈なし」と区別する。
     * see: https://docs.openssl.org/3.5/man3/SSL_export_keying_material/ */
    ret = SSL_export_keying_material(session->connection, material, sizeof(material), label, sizeof(label) - 1U,
                                     context, context_size, 1);
    if (ret != 1)
    {
        cplat_secure_zero(material, sizeof(material));
        return POTR_ERR_UNKNOWN;
    }

    memcpy(client_to_server_key, material, POTR_CRYPTO_KEY_SIZE);
    memcpy(server_to_client_key, material + POTR_CRYPTO_KEY_SIZE, POTR_CRYPTO_KEY_SIZE);
    cplat_secure_zero(material, sizeof(material));

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

const char *potr_internal_auth_session_failure_reason(const potr_internal_auth_session *session)
{
    if (session == NULL || session->state != POTR_INTERNAL_AUTH_STATE_FAILED)
    {
        return "";
    }

    return session->failure_reason;
}

/* パスフレーズの契約がないため、OpenSSL の既定の端末入力を起こさず失敗させる。 */
static int reject_password(char *buffer, int size, int writing, void *userdata)
{
    (void)buffer;
    (void)size;
    (void)writing;
    (void)userdata;

    return -1;
}

static int valid_string(const char *text)
{
    return text != NULL && text[0] != '\0';
}

static int validate_config(const potr_internal_auth_config *config)
{
    if (config == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    if (!valid_string(config->cert_file) || !valid_string(config->key_file) ||
        (config->ca_file == NULL && config->pinned_cert_count == 0U) ||
        (config->ca_file != NULL && (!valid_string(config->ca_file) || config->peer_name_count == 0U)) ||
        (config->crl_file != NULL && !valid_string(config->crl_file)) ||
        (config->pinned_cert_count != 0U && config->pinned_certs == NULL) ||
        (config->peer_name_count != 0U && config->peer_names == NULL) ||
        config->pinned_cert_count > SIZE_MAX / sizeof(X509 *) || config->peer_name_count > SIZE_MAX / sizeof(char *))
    {
        return POTR_ERR_INVALID_CONFIG;
    }

    for (size_t i = 0; i < config->pinned_cert_count; ++i)
    {
        if (!valid_string(config->pinned_certs[i]))
        {
            return POTR_ERR_INVALID_CONFIG;
        }
    }

    for (size_t i = 0; i < config->peer_name_count; ++i)
    {
        if (!valid_string(config->peer_names[i]))
        {
            return POTR_ERR_INVALID_CONFIG;
        }
    }

    return POTR_OK;
}

static int is_internal_openssl_error(unsigned long error, int lib, int reason)
{
    if (ERR_SYSTEM_ERROR(error) || lib == ERR_LIB_SYS)
    {
        return 1;
    }

    return reason == ERR_R_SYS_LIB || reason == ERR_R_BIO_LIB || reason == ERR_R_BUF_LIB ||
           reason == ERR_R_CRYPTO_LIB || reason == ERR_R_INTERNAL_ERROR ||
           reason == ERR_R_SHOULD_NOT_HAVE_BEEN_CALLED || reason == ERR_R_PASSED_NULL_PARAMETER ||
           reason == ERR_R_PASSED_INVALID_ARGUMENT || reason == ERR_R_INIT_FAIL || reason == ERR_R_DISABLED ||
           reason == ERR_R_OPERATION_FAIL || reason == ERR_R_INVALID_PROVIDER_FUNCTIONS ||
           reason == ERR_R_UNABLE_TO_GET_READ_LOCK || reason == ERR_R_UNABLE_TO_GET_WRITE_LOCK || reason == ERR_R_FATAL;
}

static int is_config_openssl_lib(int lib)
{
    return lib == ERR_LIB_PEM || lib == ERR_LIB_ASN1 || lib == ERR_LIB_OSSL_DECODER || lib == ERR_LIB_EVP ||
           lib == ERR_LIB_EC || lib == ERR_LIB_RSA || lib == ERR_LIB_DSA || lib == ERR_LIB_X509 ||
           lib == ERR_LIB_X509V3 || lib == ERR_LIB_PKCS7 || lib == ERR_LIB_PKCS12 || lib == ERR_LIB_SSL ||
           lib == ERR_LIB_PROV || lib == ERR_LIB_CMP || lib == ERR_LIB_OBJ;
}

/*
 * OpenSSL は下位層の失敗 (例: CRYPTO_malloc の ERR_R_MALLOC_FAILURE) の後に上位層が別エラーを積むため、
 * 末尾の 1 件だけではメモリ不足を見落とす。キュー全体を走査して ERR_R_MALLOC_FAILURE を最優先にする。
 * see: https://docs.openssl.org/3.5/man3/ERR_get_error/
 */
static int classify_openssl_error_queue(void)
{
    unsigned long error;
    int has_malloc_failure = 0;
    int has_config_error = 0;

    while ((error = ERR_get_error()) != 0UL)
    {
        int lib = ERR_GET_LIB(error);
        int reason = ERR_GET_REASON(error);
        if (reason == ERR_R_MALLOC_FAILURE)
        {
            has_malloc_failure = 1;
        }
        else if (is_internal_openssl_error(error, lib, reason) == 0 && is_config_openssl_lib(lib) != 0)
        {
            has_config_error = 1;
        }
    }

    if (has_malloc_failure != 0)
    {
        return POTR_ERR_OUT_OF_MEMORY;
    }

    if (has_config_error != 0)
    {
        return POTR_ERR_INVALID_CONFIG;
    }

    return POTR_ERR_UNKNOWN;
}

static int classify_openssl_alloc_error_queue(void)
{
    unsigned long error;

    while ((error = ERR_get_error()) != 0UL)
    {
        if (ERR_GET_REASON(error) == ERR_R_MALLOC_FAILURE)
        {
            return POTR_ERR_OUT_OF_MEMORY;
        }
    }

    return POTR_ERR_OUT_OF_MEMORY;
}

static int classify_openssl_bio_write_error_queue(void)
{
    unsigned long error;
    int has_malloc_failure = 0;

    while ((error = ERR_get_error()) != 0UL)
    {
        if (ERR_GET_REASON(error) == ERR_R_MALLOC_FAILURE)
        {
            has_malloc_failure = 1;
        }
    }

    return has_malloc_failure != 0 ? POTR_ERR_OUT_OF_MEMORY : POTR_ERR_UNKNOWN;
}

static int classify_pem_loop_eof(size_t loaded, size_t expected_blocks)
{
    unsigned long error;
    int has_malloc_failure = 0;
    int has_no_start_line = 0;
    int has_config_error = 0;
    int has_other_error = 0;

    while ((error = ERR_get_error()) != 0UL)
    {
        int lib = ERR_GET_LIB(error);
        int reason = ERR_GET_REASON(error);
        if (reason == ERR_R_MALLOC_FAILURE)
        {
            has_malloc_failure = 1;
        }
        else if (lib == ERR_LIB_PEM && reason == PEM_R_NO_START_LINE)
        {
            has_no_start_line = 1;
        }
        else if (is_internal_openssl_error(error, lib, reason) != 0)
        {
            has_other_error = 1;
        }
        else if (is_config_openssl_lib(lib) != 0)
        {
            has_config_error = 1;
        }
        else
        {
            has_other_error = 1;
        }
    }

    if (has_malloc_failure != 0)
    {
        return POTR_ERR_OUT_OF_MEMORY;
    }

    if (has_no_start_line != 0 && has_config_error == 0 && has_other_error == 0 && loaded > 0U &&
        loaded == expected_blocks)
    {
        return POTR_OK;
    }

    if (has_config_error != 0 || (has_no_start_line != 0 && loaded != expected_blocks))
    {
        return POTR_ERR_INVALID_CONFIG;
    }

    return POTR_ERR_UNKNOWN;
}

static void pem_scanner_init(potr_pem_scanner *scanner, const char *const *allowed_labels, size_t allowed_label_count)
{
    cplat_secure_zero(scanner, sizeof(*scanner));
    scanner->allowed_labels = allowed_labels;
    scanner->allowed_label_count = allowed_label_count;
}

static int match_allowed_pem_label(const char *label, size_t label_len, const char *const *allowed_labels,
                                   size_t allowed_label_count)
{
    for (size_t i = 0U; i < allowed_label_count; ++i)
    {
        size_t expected_len = strlen(allowed_labels[i]);
        if (label_len == expected_len && memcmp(label, allowed_labels[i], expected_len) == 0)
        {
            return 1;
        }
    }

    return 0;
}

static void pem_scanner_finish_line(potr_pem_scanner *scanner)
{
    size_t len = scanner->line_len;
    while (len > 0U && (scanner->line_buf[len - 1U] == '\r' || scanner->line_buf[len - 1U] == ' ' ||
                        scanner->line_buf[len - 1U] == '\t'))
    {
        --len;
    }

    if (len >= 5U && memcmp(scanner->line_buf, "-----", 5U) == 0)
    {
        if (scanner->line_truncated != 0)
        {
            scanner->invalid = 1;
        }
        else if (len >= 16U && memcmp(scanner->line_buf, "-----BEGIN ", 11U) == 0 &&
                 memcmp(scanner->line_buf + len - 5U, "-----", 5U) == 0)
        {
            size_t label_len = len - 16U;
            if (scanner->in_block != 0 || label_len == 0U || label_len > POTR_AUTH_PEM_LABEL_MAX_LEN ||
                match_allowed_pem_label(scanner->line_buf + 11U, label_len, scanner->allowed_labels,
                                        scanner->allowed_label_count) == 0)
            {
                scanner->invalid = 1;
            }
            else
            {
                memcpy(scanner->current_label, scanner->line_buf + 11U, label_len);
                scanner->current_label[label_len] = '\0';
                scanner->current_label_len = label_len;
                scanner->in_block = 1;
                scanner->has_body_char = 0;
            }
        }
        else if (len >= 14U && memcmp(scanner->line_buf, "-----END ", 9U) == 0 &&
                 memcmp(scanner->line_buf + len - 5U, "-----", 5U) == 0)
        {
            size_t label_len = len - 14U;
            if (scanner->in_block == 0 || scanner->has_body_char == 0 || label_len != scanner->current_label_len ||
                memcmp(scanner->line_buf + 9U, scanner->current_label, label_len) != 0)
            {
                scanner->invalid = 1;
            }
            else
            {
                scanner->in_block = 0;
                scanner->current_label[0] = '\0';
                scanner->current_label_len = 0U;
                ++scanner->block_count;
            }
        }
        else
        {
            scanner->invalid = 1;
        }
    }
    else if (scanner->in_block != 0 && scanner->line_has_non_ws != 0)
    {
        scanner->has_body_char = 1;
    }

    scanner->line_buf[0] = '\0';
    scanner->line_len = 0U;
    scanner->line_has_non_ws = 0;
    scanner->line_truncated = 0;
}

static void pem_scanner_feed_chunk(potr_pem_scanner *scanner, const unsigned char *chunk, size_t size)
{
    scanner->total_size += size;

    for (size_t i = 0U; i < size; ++i)
    {
        unsigned char ch = chunk[i];
        if (ch == '\0')
        {
            scanner->invalid = 1;
            continue;
        }

        if (ch == '\n')
        {
            pem_scanner_finish_line(scanner);
            continue;
        }

        if (ch != ' ' && ch != '\t' && ch != '\r')
        {
            scanner->line_has_non_ws = 1;
        }

        if (scanner->line_len < POTR_AUTH_PEM_LINE_HEAD_MAX_LEN)
        {
            scanner->line_buf[scanner->line_len++] = (char)ch;
            scanner->line_buf[scanner->line_len] = '\0';
        }
        else
        {
            scanner->line_truncated = 1;
        }
    }
}

/*
 * パスを OpenSSL へ渡して開き直さず、cplat_fopen() で開いた単一ハンドルから EOF まで読み切って
 * メモリ BIO (BIO_s_secmem) へ蓄積してから解析する。これにより、オープン後のパス差し替えを防ぎ、
 * Windows での UTF-8 非 ASCII パスでも cplat と一貫した結果を得る。
 * 秘密鍵を含む全チャンクは使用後および全終了経路で容量全体を消去する。
 * see: https://docs.openssl.org/3.5/man3/BIO_s_mem/
 */
static int load_file_to_secmem_bio(const char *path, const char *const *allowed_labels, size_t allowed_label_count,
                                   size_t min_blocks, size_t max_blocks, BIO **bio_out, size_t *block_count_out)
{
    FILE *fp = NULL;
    BIO *bio = NULL;
    const BIO_METHOD *method;
    unsigned char chunk[POTR_AUTH_FILE_CHUNK_SIZE];
    potr_pem_scanner scanner;
    int ret = POTR_OK;

    *bio_out = NULL;

    if (block_count_out != NULL)
    {
        *block_count_out = 0U;
    }

    pem_scanner_init(&scanner, allowed_labels, allowed_label_count);

    fp = cplat_fopen(path, "rb", NULL);
    if (fp == NULL)
    {
        cplat_secure_zero(&scanner, sizeof(scanner));
        return POTR_ERR_IO;
    }

    if (setvbuf(fp, NULL, _IONBF, 0U) != 0)
    {
        /* 読み取り前のバッファリング設定失敗の後始末であり、すでに POTR_ERR_IO を返すため戻り値は破棄する。 */
        (void)fclose(fp);
        cplat_secure_zero(&scanner, sizeof(scanner));
        return POTR_ERR_IO;
    }

    ERR_clear_error();
    method = BIO_s_secmem();
    if (method == NULL)
    {
        /* BIO メソッド取得に失敗した後のクリーンアップであり、すでに POTR_ERR_UNKNOWN を返すため戻り値は破棄する。 */
        (void)fclose(fp);
        cplat_secure_zero(&scanner, sizeof(scanner));
        return POTR_ERR_UNKNOWN;
    }

    bio = BIO_new(method);
    if (bio == NULL)
    {
        ret = classify_openssl_alloc_error_queue();

        /* メモリ BIO 確保失敗の後始末であり、すでに POTR_ERR_OUT_OF_MEMORY を返すため戻り値は破棄する。 */
        (void)fclose(fp);
        cplat_secure_zero(&scanner, sizeof(scanner));
        return ret;
    }

    for (;;)
    {
        size_t read_bytes = fread(chunk, 1U, sizeof(chunk), fp);

        if (ferror(fp) != 0)
        {
            ret = POTR_ERR_IO;
            break;
        }

        if (read_bytes == 0U)
        {
            break;
        }

        pem_scanner_feed_chunk(&scanner, chunk, read_bytes);
        ERR_clear_error();
        int written = BIO_write(bio, chunk, (int)read_bytes);
        cplat_secure_zero(chunk, sizeof(chunk));

        if (written != (int)read_bytes)
        {
            ret = classify_openssl_bio_write_error_queue();
            break;
        }
    }

    cplat_secure_zero(chunk, sizeof(chunk));

    /* 読み取り専用で開いたファイルであり、全量の読み取り後または失敗経路での閉鎖のため戻り値は破棄する。 */
    (void)fclose(fp);

    if (ret == POTR_OK)
    {
        if (scanner.line_len > 0U || scanner.line_truncated != 0)
        {
            pem_scanner_finish_line(&scanner);
        }

        if (scanner.total_size == 0U || scanner.invalid != 0 || scanner.in_block != 0 ||
            scanner.block_count < min_blocks || scanner.block_count > max_blocks)
        {
            ret = POTR_ERR_INVALID_CONFIG;
        }
    }

    size_t block_count = scanner.block_count;
    cplat_secure_zero(&scanner, sizeof(scanner));

    if (ret == POTR_OK)
    {
        ERR_clear_error();

        if (BIO_set_mem_eof_return(bio, 0) <= 0)
        {
            ret = classify_openssl_bio_write_error_queue();
        }
    }

    if (ret != POTR_OK)
    {
        /*
         * 読み取り失敗または形式不正時に未譲渡のメモリ BIO を解放するため、戻り値は破棄する。
         * see: https://docs.openssl.org/3.5/man3/BIO_new/
         */
        (void)BIO_free(bio);
        return ret;
    }

    *bio_out = bio;

    if (block_count_out != NULL)
    {
        *block_count_out = block_count;
    }

    return POTR_OK;
}

static int load_pinned_certificate(const char *path, X509 **certificate_out)
{
    BIO *bio = NULL;
    size_t expected_blocks = 0U;
    X509 *certificate;
    int ret;

    *certificate_out = NULL;
    ret = load_file_to_secmem_bio(path, kCertPemLabels, CPLAT_COUNTOF(kCertPemLabels), 1U, 1U, &bio, &expected_blocks);
    if (ret != POTR_OK)
    {
        return ret;
    }

    (void)expected_blocks;

    ERR_clear_error();
    certificate = PEM_read_bio_X509(bio, NULL, NULL, NULL);

    /*
     * 読み取り専用のメモリ BIO を読み終えた後の解放であり、閉じる際に失う書き込みがなく、
     * 証明書の読み込みの結果は変わらないため、戻り値は明示的に破棄する。
     * see: https://docs.openssl.org/3.5/man3/BIO_new/
     */
    (void)BIO_free(bio);

    if (certificate == NULL)
    {
        return classify_openssl_error_queue();
    }

    ERR_clear_error();
    *certificate_out = certificate;

    return POTR_OK;
}

static int copy_trust_config(potr_internal_auth_credentials *credentials, const potr_internal_auth_config *config)
{
    if (config->pinned_cert_count != 0U)
    {
        credentials->pinned_certs =
            (X509 **)cplat_calloc(config->pinned_cert_count, sizeof(*credentials->pinned_certs));
        if (credentials->pinned_certs == NULL)
        {
            return POTR_ERR_OUT_OF_MEMORY;
        }

        for (size_t i = 0; i < config->pinned_cert_count; ++i)
        {
            int ret = load_pinned_certificate(config->pinned_certs[i], &credentials->pinned_certs[i]);
            if (ret != POTR_OK)
            {
                return ret;
            }

            ++credentials->pinned_cert_count;
        }
    }

    if (config->peer_name_count != 0U)
    {
        credentials->peer_names = (char **)cplat_calloc(config->peer_name_count, sizeof(*credentials->peer_names));
        if (credentials->peer_names == NULL)
        {
            return POTR_ERR_OUT_OF_MEMORY;
        }

        for (size_t i = 0; i < config->peer_name_count; ++i)
        {
            credentials->peer_names[i] = cplat_strdup(config->peer_names[i]);
            if (credentials->peer_names[i] == NULL)
            {
                return POTR_ERR_OUT_OF_MEMORY;
            }

            ++credentials->peer_name_count;
        }
    }

    return POTR_OK;
}

static int load_cert_chain(SSL_CTX *context, const char *path)
{
    BIO *bio = NULL;
    size_t expected_blocks = 0U;
    size_t loaded = 0U;
    int ret = load_file_to_secmem_bio(path, kCertPemLabels, CPLAT_COUNTOF(kCertPemLabels), 1U, SIZE_MAX, &bio,
                                      &expected_blocks);
    if (ret != POTR_OK)
    {
        return ret;
    }

    for (;;)
    {
        X509 *certificate;
        ERR_clear_error();
        certificate = PEM_read_bio_X509(bio, NULL, NULL, NULL);
        if (certificate == NULL)
        {
            ret = classify_pem_loop_eof(loaded, expected_blocks);

            /*
             * 読み取り専用のメモリ BIO を読み終えた後の解放であり、閉じる際に失う書き込みがなく、
             * 証明書の読み込みの結果は変わらないため、戻り値は明示的に破棄する。
             * see: https://docs.openssl.org/3.5/man3/BIO_new/
             */
            (void)BIO_free(bio);
            return ret;
        }

        ERR_clear_error();

        if (loaded == 0U)
        {
            /* SSL_CTX_use_certificate は参照数を増やすため、成否を問わずローカル参照を解放する。 */
            ret = SSL_CTX_use_certificate(context, certificate);
            X509_free(certificate);
        }
        else
        {
            /*
             * SSL_CTX_add_extra_chain_cert は成功時だけ certificate の所有権を受け取り、
             * 失敗時は呼び出し側が解放する。
             * see: https://docs.openssl.org/3.5/man3/SSL_CTX_add_extra_chain_cert/
             */
            ret = (int)SSL_CTX_add_extra_chain_cert(context, certificate);
            if (ret != 1)
            {
                X509_free(certificate);
            }
        }

        if (ret != 1)
        {
            /* エラー キューから返却コードを確定するため、未譲渡のメモリ BIO を解放して戻り値は破棄する。 */
            (void)BIO_free(bio);
            return classify_openssl_error_queue();
        }

        ++loaded;
    }
}

/*
 * 証明書 1 つの分を、証明書の数と一覧の大きさへ加える。
 * DTLS 1.2 の長さの欄は TLS 1.3 より短いが、同じ証明書が UDP と TCP で同じ結果になるように、
 * 長いほうの TLS 1.3 の長さの欄で数える。
 */
static int add_certificate_size(X509 *certificate, size_t *count, size_t *size)
{
    int der_size = -1;

    if (certificate != NULL)
    {
        /* 出力先に NULL を渡すと、DER 形式の大きさだけを返す。
         * see: https://docs.openssl.org/3.5/man3/d2i_X509/ */
        der_size = i2d_X509(certificate, NULL);
    }

    if (der_size <= 0)
    {
        return POTR_ERR_UNKNOWN;
    }

    ++*count;
    *size += (size_t)der_size + CERTIFICATE_ENTRY_OVERHEAD_SIZE;

    return POTR_OK;
}

static int add_certificate_sizes(STACK_OF(X509) * certificates, size_t *count, size_t *size)
{
    int ret = POTR_OK;

    if (certificates == NULL || sk_X509_num(certificates) <= 0)
    {
        return POTR_ERR_UNKNOWN;
    }

    for (int i = 0; ret == POTR_OK && i < sk_X509_num(certificates); ++i)
    {
        ret = add_certificate_size(sk_X509_value(certificates, i), count, size);
    }

    return ret;
}

/*
 * 秘密鍵は secmem メモリ BIO へ読み込んだ上で reject_password を明示指定して復号し、
 * 対話でのパスフレーズ入力を行わない。
 * see: https://docs.openssl.org/3.5/man3/PEM_read_bio_PrivateKey/
 */
static int load_private_key(SSL_CTX *context, const char *path)
{
    BIO *bio = NULL;
    size_t expected_blocks = 0U;
    EVP_PKEY *key;
    int ret =
        load_file_to_secmem_bio(path, kKeyPemLabels, CPLAT_COUNTOF(kKeyPemLabels), 1U, 1U, &bio, &expected_blocks);
    if (ret != POTR_OK)
    {
        return ret;
    }

    (void)expected_blocks;

    ERR_clear_error();
    key = PEM_read_bio_PrivateKey(bio, NULL, reject_password, NULL);

    /*
     * 読み取り専用のメモリ BIO を読み終えた後の解放であり、閉じる際に失う書き込みがなく、
     * 秘密鍵の読み込みの結果は変わらないため、戻り値は明示的に破棄する。
     * see: https://docs.openssl.org/3.5/man3/BIO_new/
     */
    (void)BIO_free(bio);

    if (key == NULL)
    {
        return classify_openssl_error_queue();
    }

    ERR_clear_error();
    ret = SSL_CTX_use_PrivateKey(context, key);

    /* SSL_CTX_use_PrivateKey は参照数を増やすため、ローカル参照は常にここで解放する。 */
    EVP_PKEY_free(key);

    if (ret != 1)
    {
        return classify_openssl_error_queue();
    }

    return POTR_OK;
}

static int load_ca_certificates(SSL_CTX *context, const char *path)
{
    BIO *bio = NULL;
    size_t expected_blocks = 0U;
    size_t loaded = 0U;
    X509_STORE *store;
    int ret = load_file_to_secmem_bio(path, kCertPemLabels, CPLAT_COUNTOF(kCertPemLabels), 1U, SIZE_MAX, &bio,
                                      &expected_blocks);
    if (ret != POTR_OK)
    {
        return ret;
    }

    store = SSL_CTX_get_cert_store(context);

    for (;;)
    {
        X509 *certificate;
        ERR_clear_error();
        certificate = PEM_read_bio_X509(bio, NULL, NULL, NULL);
        if (certificate == NULL)
        {
            ret = classify_pem_loop_eof(loaded, expected_blocks);

            /*
             * 読み取り専用のメモリ BIO を読み終えた後の解放であり、閉じる際に失う書き込みがなく、
             * 信頼証明書の読み込みの結果は変わらないため、戻り値は明示的に破棄する。
             * see: https://docs.openssl.org/3.5/man3/BIO_new/
             */
            (void)BIO_free(bio);
            return ret;
        }

        /* store は参照数を増やすため、読み込んだ証明書のローカル参照はここで解放する。
         * see: https://docs.openssl.org/3.5/man3/X509_STORE_add_cert/ */
        ERR_clear_error();
        ret = X509_STORE_add_cert(store, certificate);
        X509_free(certificate);

        if (ret != 1)
        {
            /* 失敗分類後に終了するため、読み取り専用のメモリ BIO の解放戻り値は明示的に破棄する。 */
            (void)BIO_free(bio);
            return classify_openssl_error_queue();
        }

        ++loaded;
    }
}

/*
 * 失効リストを証明書ストアへ追加し、失効の検査を有効にする。
 * next_update_out には、次回の更新予定のうち最も早い日時の写しを設定する。どの失効リストにも予定がない場合は NULL のままにする。
 */
static int load_revocations(X509_STORE *store, const char *path, ASN1_TIME **next_update_out)
{
    BIO *bio = NULL;
    size_t expected_blocks = 0U;
    X509_CRL *revocations;
    size_t loaded = 0U;
    int ret = load_file_to_secmem_bio(path, kCrlPemLabels, CPLAT_COUNTOF(kCrlPemLabels), 1U, SIZE_MAX, &bio,
                                      &expected_blocks);
    if (ret != POTR_OK)
    {
        return ret;
    }

    for (;;)
    {
        ERR_clear_error();
        revocations = PEM_read_bio_X509_CRL(bio, NULL, NULL, NULL);
        if (revocations == NULL)
        {
            ret = classify_pem_loop_eof(loaded, expected_blocks);

            /*
             * 読み取り専用のメモリ BIO を読み終えた後の解放であり、閉じる際に失う書き込みがなく、
             * 失効リストの読み込みの結果は変わらないため、戻り値は明示的に破棄する。
             * see: https://docs.openssl.org/3.5/man3/BIO_new/
             */
            (void)BIO_free(bio);

            if (ret != POTR_OK)
            {
                return ret;
            }

            break;
        }

        /* store は参照数を増やすため、読み込んだ CRL の所有権をここで解放する。
         * see: https://docs.openssl.org/3.5/man3/X509_STORE_add_cert/ */
        ERR_clear_error();
        ret = X509_STORE_add_crl(store, revocations);

        if (ret == 1)
        {
            ret = keep_earliest_time(next_update_out, X509_CRL_get0_nextUpdate(revocations));
        }

        X509_CRL_free(revocations);

        if (ret != 1)
        {
            /* 失敗分類後に終了するため、読み取り専用のメモリ BIO を解放して戻り値は明示的に破棄する。 */
            (void)BIO_free(bio);
            return classify_openssl_error_queue();
        }

        ++loaded;
    }

    ERR_clear_error();

    if (X509_STORE_set_flags(store, X509_V_FLAG_CRL_CHECK | X509_V_FLAG_CRL_CHECK_ALL) != 1)
    {
        return classify_openssl_error_queue();
    }

    return POTR_OK;
}

/* 2 つの日時のうち早いほうの写しを残す。日時がない (NULL) 候補は無視する。成功時は 1、メモリ不足の場合は 0 を返す。 */
static int keep_earliest_time(ASN1_TIME **earliest, const ASN1_TIME *candidate)
{
    ASN1_TIME *copy;

    if (candidate == NULL || (*earliest != NULL && ASN1_TIME_compare(candidate, *earliest) >= 0))
    {
        return 1;
    }

    copy = ASN1_STRING_dup(candidate);
    if (copy == NULL)
    {
        return 0;
    }

    ASN1_TIME_free(*earliest);
    *earliest = copy;

    return 1;
}

/*
 * 信頼する CA の証明書を、別の証明書ストアへ写す。
 * CA のファイルを読み直さないよう、開いたときに読み込んだ証明書を使う。
 * see: https://docs.openssl.org/3.5/man3/X509_STORE_get0_param/
 */
static int copy_trusted_certificates(X509_STORE *destination, X509_STORE *source)
{
    STACK_OF(X509) * certificates;
    int ret = POTR_OK;

    ERR_clear_error();
    certificates = X509_STORE_get1_all_certs(source);
    if (certificates == NULL)
    {
        return classify_openssl_alloc_error_queue();
    }

    for (int i = 0; i < sk_X509_num(certificates); ++i)
    {
        X509 *certificate = sk_X509_value(certificates, i);

        ERR_clear_error();

        if (ret == POTR_OK && X509_STORE_add_cert(destination, certificate) != 1)
        {
            ret = classify_openssl_error_queue();
        }

        X509_free(certificate);
    }

    sk_X509_free(certificates);

    return ret;
}

static int matches_peer_name(const potr_internal_auth_credentials *credentials,
                             const potr_internal_auth_session *session, X509 *certificate)
{
    GENERAL_NAMES *names = (GENERAL_NAMES *)X509_get_ext_d2i(certificate, NID_subject_alt_name, NULL, NULL);
    int matched = 0;

    if (names == NULL)
    {
        return 0;
    }

    /* CN へのフォールバック、ワイルドカード、文字の正規化を避け、SAN の長さとバイト列を照合する。
     * see: https://docs.openssl.org/3.5/man3/X509V3_get_d2i/
     * see: https://docs.openssl.org/3.5/man3/ASN1_STRING_length/ */
    for (int i = 0; i < sk_GENERAL_NAME_num(names) && !matched; ++i)
    {
        const GENERAL_NAME *name = sk_GENERAL_NAME_value(names, i);
        const ASN1_IA5STRING *value = NULL;

        if (name->type == GEN_DNS)
        {
            value = name->d.dNSName;
        }
        else if (name->type == GEN_URI)
        {
            value = name->d.uniformResourceIdentifier;
        }

        if (value != NULL)
        {
            int length = ASN1_STRING_length(value);
            const unsigned char *data = ASN1_STRING_get0_data(value);

            if (session != NULL && session->expected_peer_name != NULL && session->expected_peer_name[0] != '\0')
            {
                size_t expected_length = strlen(session->expected_peer_name);
                if (length > 0 && (size_t)length == expected_length &&
                    memcmp(data, session->expected_peer_name, expected_length) == 0)
                {
                    matched = 1;
                    break;
                }
            }
            else
            {
                for (size_t j = 0; j < credentials->peer_name_count; ++j)
                {
                    size_t expected_length = strlen(credentials->peer_names[j]);
                    if (length > 0 && (size_t)length == expected_length &&
                        memcmp(data, credentials->peer_names[j], expected_length) == 0)
                    {
                        matched = 1;
                        break;
                    }
                }
            }
        }
    }

    GENERAL_NAMES_free(names);

    return matched;
}

static const char *verification_reason(const int error)
{
    switch (error)
    {
    case X509_V_ERR_CERT_HAS_EXPIRED:
    case X509_V_ERR_CERT_NOT_YET_VALID:
    case X509_V_ERR_ERROR_IN_CERT_NOT_BEFORE_FIELD:
    case X509_V_ERR_ERROR_IN_CERT_NOT_AFTER_FIELD:
        return "certificate expired or not yet valid";
    case X509_V_ERR_CERT_REVOKED:
        return "certificate revoked";
    case X509_V_ERR_UNABLE_TO_GET_CRL:
    case X509_V_ERR_CRL_HAS_EXPIRED:
    case X509_V_ERR_CRL_NOT_YET_VALID:
        return "revocation list unavailable or invalid";
    default:
        return "untrusted CA or invalid certificate chain";
    }
}

/* 検証全体を差し替え、直接登録を CA 検証と独立した受理条件として扱う。期待する証明書名は、どちらの条件でも照合する。
 * 成功時も store のエラーを明示する。session の app data は他のモジュールには公開しない。
 * see: https://docs.openssl.org/3.5/man3/SSL_CTX_set_cert_verify_callback/
 * see: https://docs.openssl.org/3.5/man3/SSL_CTX_set_verify/ */
static int verify_certificate(X509_STORE_CTX *store, void *userdata)
{
    SSL *connection = (SSL *)X509_STORE_CTX_get_ex_data(store, SSL_get_ex_data_X509_STORE_CTX_idx());
    potr_internal_auth_session *session = (potr_internal_auth_session *)SSL_get_app_data(connection);

    /* 認証情報は session が保持するため、登録時に渡した値は使わない。 */
    (void)userdata;

    return check_peer_certificate(session, store);
}

/*
 * 鍵を確立するときと、確立した後の再検証で、同じ条件により相手の証明書を検証する。
 * 合格した場合は 1、不合格の場合は 0 を返し、不合格の理由を session に設定する。
 */
static int check_peer_certificate(potr_internal_auth_session *session, X509_STORE_CTX *store)
{
    const potr_internal_auth_credentials *credentials = session->credentials;
    X509 *certificate = X509_STORE_CTX_get0_cert(store);
    int error = X509_V_ERR_APPLICATION_VERIFICATION;
    int is_pinned = 0;

    session->verified_revision = credentials->revocation_revision;

    if (certificate == NULL)
    {
        session->failure_reason = "peer certificate missing";
    }
    else if (X509_cmp_current_time(X509_get0_notBefore(certificate)) != X509_CMP_TIME_BEFORE ||
             X509_cmp_current_time(X509_get0_notAfter(certificate)) != X509_CMP_TIME_AFTER)
    {
        /* 比較関数の 0 は日時の形式エラーであり、同時刻ではない。
         * see: https://docs.openssl.org/3.5/man3/X509_cmp_time/ */
        error = X509_V_ERR_CERT_HAS_EXPIRED;
        session->failure_reason = verification_reason(error);
    }
    else
    {
        for (size_t i = 0; i < credentials->pinned_cert_count; ++i)
        {
            /* 公開鍵や subject だけでなく証明書全体を照合する。
             * see: https://docs.openssl.org/3.5/man3/X509_cmp/ */
            if (X509_cmp(certificate, credentials->pinned_certs[i]) == 0)
            {
                is_pinned = 1;
                break;
            }
        }

        /*
         * 直接登録の一覧はサービスで 1 つであり、一致だけでは、登録済みのどの相手かを区別できない。
         * セッションに期待する証明書名があれば、別の相手の証明書で名乗れないよう、直接登録でも名前を照合する。
         */
        if (is_pinned != 0)
        {
            if (session->expected_peer_name == NULL || matches_peer_name(credentials, session, certificate))
            {
                X509_STORE_CTX_set_error(store, X509_V_OK);
                return 1;
            }

            error = X509_V_ERR_HOSTNAME_MISMATCH;
            session->failure_reason = "peer name mismatch";
        }
        else if (credentials->has_ca)
        {
            if (X509_verify_cert(store) == 1)
            {
                if (matches_peer_name(credentials, session, certificate))
                {
                    X509_STORE_CTX_set_error(store, X509_V_OK);
                    return 1;
                }

                error = X509_V_ERR_HOSTNAME_MISMATCH;
                session->failure_reason = "peer name mismatch";
            }
            else
            {
                error = X509_STORE_CTX_get_error(store);
                session->failure_reason = verification_reason(error);
            }
        }
        else
        {
            session->failure_reason = "peer certificate not registered";
        }
    }

    X509_STORE_CTX_set_error(store, error);

    return 0;
}

static int configure_context(potr_internal_auth_credentials *credentials, const potr_internal_auth_config *config)
{
    SSL_CTX *context = credentials->context;
    int version = TLS1_3_VERSION;

    if (credentials->transport == POTR_INTERNAL_AUTH_TRANSPORT_DATAGRAM)
    {
        version = DTLS1_2_VERSION;
    }

    /* チケットを無効にするだけでは TLS 1.3 の stateful ticket は止まらないため枚数も 0 にする。
     * EC グループだけを許可し、TLS 1.3 の既定に含まれるハイブリッド鍵交換も除外する。
     * 相手の証明書の一覧は、UDP と TCP に共通の上限で制限する。
     * SSL_CTX_set_options は設定後のオプションのビット集合、SSL_CTX_set_session_cache_mode は変更前のキャッシュ モード、
     * SSL_CTX_set_max_cert_list は変更前の上限を返し、どれも失敗を表さないため、この 3 つの戻り値は明示的に破棄する。
     * see: https://docs.openssl.org/3.5/man3/SSL_CTX_set_options/
     * see: https://docs.openssl.org/3.5/man3/SSL_CTX_set_session_cache_mode/
     * see: https://docs.openssl.org/3.5/man3/SSL_CTX_set_max_cert_list/
     * see: https://docs.openssl.org/3.5/man3/SSL_CTX_set_num_tickets/
     * see: https://docs.openssl.org/3.5/man3/SSL_CTX_set1_curves/ */
    (void)SSL_CTX_set_options(context, SSL_OP_NO_TICKET | SSL_OP_NO_RENEGOTIATION);
    (void)SSL_CTX_set_session_cache_mode(context, SSL_SESS_CACHE_OFF);
    (void)SSL_CTX_set_max_cert_list(context, (long)POTR_INTERNAL_AUTH_CERTIFICATE_LIST_MAX);

    if (SSL_CTX_set_min_proto_version(context, version) != 1 || SSL_CTX_set_max_proto_version(context, version) != 1 ||
        SSL_CTX_set_cipher_list(context, "ECDHE-ECDSA-AES256-GCM-SHA384:ECDHE-RSA-AES256-GCM-SHA384") != 1 ||
        SSL_CTX_set_ciphersuites(context, "TLS_AES_256_GCM_SHA384") != 1 ||
        SSL_CTX_set1_groups_list(context, "P-256:P-384:P-521:X25519:X448") != 1 ||
        SSL_CTX_set_num_tickets(context, 0) != 1)
    {
        return POTR_ERR_UNKNOWN;
    }

    SSL_CTX_set_verify(context, SSL_VERIFY_PEER | SSL_VERIFY_FAIL_IF_NO_PEER_CERT, NULL);
    SSL_CTX_set_cert_verify_callback(context, verify_certificate, credentials);
    SSL_CTX_set_default_passwd_cb(context, reject_password);

    /* OpenSSL が秘密鍵を所有し、参照数が 0 になった際に消去して解放する。
     * porter は秘密鍵の平文コピーを保持しない。
     * see: https://docs.openssl.org/3.5/man3/SSL_CTX_use_certificate/
     * see: https://docs.openssl.org/3.5/man3/EVP_PKEY_new/
     * see: https://github.com/openssl/openssl/blob/openssl-3.5.10/crypto/ec/ec_key.c */
    {
        int ret = load_cert_chain(context, config->cert_file);
        if (ret != POTR_OK)
        {
            return ret;
        }

        ret = load_private_key(context, config->key_file);
        if (ret != POTR_OK)
        {
            return ret;
        }
    }

    ERR_clear_error();

    if (SSL_CTX_check_private_key(context) != 1)
    {
        return classify_openssl_error_queue();
    }

    if (config->ca_file != NULL)
    {
        int ret = load_ca_certificates(context, config->ca_file);
        if (ret != POTR_OK)
        {
            return ret;
        }

        credentials->has_ca = 1;
    }

    if (config->crl_file != NULL)
    {
        credentials->crl_file = cplat_strdup(config->crl_file);
        if (credentials->crl_file == NULL)
        {
            return POTR_ERR_OUT_OF_MEMORY;
        }

        return load_revocations(SSL_CTX_get_cert_store(context), config->crl_file, &credentials->crl_next_update);
    }

    return POTR_OK;
}

static void fail_session(potr_internal_auth_session *session, const char *reason)
{
    session->state = POTR_INTERNAL_AUTH_STATE_FAILED;

    if (session->failure_reason[0] == '\0')
    {
        session->failure_reason = reason;
    }
}

/*
 * 汎用の失敗の理由に、OpenSSL のエラー キューの最後のエラーの理由を付けて失敗を記録します。
 * ERR_reason_error_string は OpenSSL が持つ静的な理由の文字列を返し、未登録のコードでは NULL を返します。
 * 理由の文字列は鍵や証明書の内容を含みません。付けられない場合は汎用の理由だけを記録します。
 * see: https://docs.openssl.org/3.5/man3/ERR_error_string/
 */
static void fail_session_with_detail(potr_internal_auth_session *session, const char *reason,
                                     const unsigned long detail)
{
    const char *detail_reason;
    int ret = CPLAT_ERR_UNKNOWN;

    if (session->failure_reason[0] == '\0' && detail != 0UL)
    {
        detail_reason = ERR_reason_error_string(detail);
        if (detail_reason != NULL)
        {
            ret = cplat_snprintf(session->failure_text, sizeof(session->failure_text), "%s (OpenSSL: %s)", reason,
                                 detail_reason);
        }
        else
        {
            ret = cplat_snprintf(session->failure_text, sizeof(session->failure_text), "%s (OpenSSL error 0x%08lx)",
                                 reason, detail);
        }
    }

    if (ret == CPLAT_OK)
    {
        reason = session->failure_text;
    }

    fail_session(session, reason);
}

static void advance_handshake(potr_internal_auth_session *session, const int established_input)
{
    int ret;
    ERR_clear_error();

    if (established_input)
    {
        uint8_t unexpected_data;
        size_t read_length = 0;

        /* 確立後も DTLS の最終 flight の再送要求を処理する。アプリケーション データは受理しない。
         * see: https://docs.openssl.org/3.5/man3/SSL_read/ */
        ret = SSL_read_ex(session->connection, &unexpected_data, sizeof(unexpected_data), &read_length);
        if (ret == 1)
        {
            fail_session(session, "unexpected application data");
            return;
        }
    }
    else
    {
        ret = SSL_do_handshake(session->connection);
        if (ret == 1)
        {
            if (SSL_get0_peer_certificate(session->connection) == NULL)
            {
                fail_session(session, "peer certificate missing");
            }
            else if (session->verified_revision != session->credentials->revocation_revision &&
                     potr_internal_auth_session_reverify(session) != POTR_OK)
            {
                /* 証明書の検証の後、完了するまでの間に失効リストが入れ替わった。 */
                fail_session(session, "peer certificate rejected");
            }
            else
            {
                session->state = POTR_INTERNAL_AUTH_STATE_ESTABLISHED;
            }

            return;
        }
    }

    /* SSL_get_error は同じスレッドで、別の OpenSSL 呼び出しを挟まずに判定する。
     * see: https://docs.openssl.org/3.5/man3/SSL_get_error/ */
    int error = SSL_get_error(session->connection, ret);
    if (error != SSL_ERROR_WANT_READ && error != SSL_ERROR_WANT_WRITE)
    {
        unsigned long detail = ERR_peek_last_error();
        if (ERR_GET_LIB(detail) == ERR_LIB_SSL && ERR_GET_REASON(detail) == SSL_R_PEER_DID_NOT_RETURN_A_CERTIFICATE)
        {
            fail_session(session, "peer certificate missing");
        }
        else
        {
            fail_session_with_detail(session, "handshake failed or peer rejected certificate", detail);
        }
    }
}
