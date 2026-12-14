/**
 *******************************************************************************
 *  @file           porter-trace-config.c
 *  @brief          トレース専用ファイルの記録設定を変更するコマンドを実装します。
 *  @author         Tetsuo Honda
 *  @date           2026/12/15
 *  @version        1.0.0
 *
 *  トレース専用ファイル (`<name>.trace.jsonc`) のうち、指定したサービスの記録設定だけを
 *  テキストとして書き換える CLI コマンドです。\n
 *  値の部分だけを置き換え、ほかのサービスの設定とコメントを残します。\n
 *  同じディレクトリの一時ファイルに書き、元のファイルの所有者、グループ、権限を引き継いでから
 *  cplat_rename() で置き換えます。トレースのスレッドが書きかけの内容を読むことはありません。\n
 *  エラーの識別と終了コードの扱いは、共通のコーディング規範の「プロセスの終了コード」に従います。
 *
 *  @par            使用方法
    @code{.sh}
    porter-trace-config set     (--config PATH | --trace-file PATH) --service ID KEY=VALUE [KEY=VALUE ...]
    porter-trace-config clear   (--config PATH | --trace-file PATH) (--service ID | --all)
    porter-trace-config disable (--config PATH | --trace-file PATH) (--service ID | --all)
    @endcode
 *
 *  @par            操作
 *  @parblock
 *  Table: porter-trace-config の操作
 *
 *  | 操作    | 動作                                                                                     |
 *  | ------- | ---------------------------------------------------------------------------------------- |
 *  | set     | 指定したキーの値を置き換えます。キー、サービスの項目、専用ファイルがなければ追加します。 |
 *  | clear   | 対象のサービスの項目を取り除きます。                                                     |
 *  | disable | 対象のサービスの項目を残し、`enabled` を `false` にします。                              |
 *  @endparblock
 *
 *  @par            値の書き方
 *  @parblock
 *  Table: porter-trace-config の値の書き方
 *
 *  | 型                                  | 書き方                                  | 例                               |
 *  | ----------------------------------- | --------------------------------------- | -------------------------------- |
 *  | 真偽値 (enabled、plaintext)         | true か false                           | enabled=false                    |
 *  | 整数 (head_bytes など)              | 10 進                                   | head_bytes=64                    |
 *  | 文字列 (verbosity、output_dir)      | 引用符なし                              | verbosity=head_n                 |
 *  | 文字列の配列 (allow_body_types)     | コンマ区切り。空にすると空の配列        | allow_body_types=PING,REPORT     |
 *  @endparblock
 *
 *  @attention      set は、置き換える前に、変更したサービスの項目を構成の検査と同じ規則で検査します。
 *                  誤りがあれば置き換えません。ほかのサービスの誤りは警告として標準エラーへ出し、
 *                  置き換えは行います。clear と disable は検査しません。
 *
 *  @par            終了コード
 *  @parblock
 *  Table: porter-trace-config の終了コード
 *
 *  | 終了コード | 意味                                                                                       |
 *  | ---------- | ------------------------------------------------------------------------------------------ |
 *  | 0          | 成功 (変更がない場合と -h の表示の成功を含みます)。                                        |
 *  | 1          | 実行の失敗 (引数の誤り、I/O 失敗、メモリ不足、権限の引き継ぎの失敗、置き換えの失敗)。      |
 *  | 2          | 設定の誤り (専用ファイルを JSONC として解析できない、対象の項目の誤り、set の検査の誤り)。 |
 *  @endparblock
 *
 *******************************************************************************
 */

#include <cplat/argparser/argparser.h>
#include <cplat/base/platform.h>
#include <cplat/base/result.h>
#include <cplat/clock/timespan.h>
#include <cplat/console/console.h>
#include <cplat/crt/file.h>
#include <cplat/crt/stdio.h>
#include <cplat/crt/stdlib.h>
#include <cplat/crt/string.h>
#include <cplat/crt/unistd.h>
#include <cplat/sync/sync.h>

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <porter.h>
#include <porter/porter_result.h>

/** 終了コード: 成功。 */
#define EXIT_CODE_OK 0
/** 終了コード: コマンド自身の実行失敗。 */
#define EXIT_CODE_EXEC_FAILURE 1
/** 終了コード: 設定の誤りあり。 */
#define EXIT_CODE_INVALID_CONFIG 2

/** 変更できる記録設定のキーの数。set で指定できるキーの上限でもあります。 */
#define TRACE_KEY_COUNT 9U

/** JSONC の入れ子の上限。専用ファイルの正しい形は 3 段で足ります。 */
#define JSONC_DEPTH_MAX 64U

/** 位置がないことを表す値。 */
#define POSITION_NONE SIZE_MAX

/** 一時ファイルの名前を試す回数。 */
#define TEMP_NAME_ATTEMPTS 100U

/** 置き換えの再試行の回数 (初回の試行を含めない)。 */
#define RENAME_RETRY_COUNT 2U

/** 置き換えの再試行の間隔 [秒]。 */
#define RENAME_RETRY_INTERVAL_SECONDS 3

/** 値の型: 真偽値。 */
#define VALUE_KIND_BOOL 1
/** 値の型: 整数。 */
#define VALUE_KIND_INTEGER 2
/** 値の型: 文字列。 */
#define VALUE_KIND_STRING 3
/** 値の型: 文字列の配列。 */
#define VALUE_KIND_STRING_ARRAY 4

/** 伸長できるテキストの領域です。 */
typedef struct text_buffer
{
    char *data;      /**< NUL 終端のテキスト。 */
    size_t length;   /**< NUL を除く長さ [byte]。 */
    size_t capacity; /**< 確保済みの大きさ [byte]。 */
} text_buffer;

/** JSONC のオブジェクトのメンバー 1 件の位置です。 */
typedef struct jsonc_member
{
    size_t member_start; /**< キーの開きの引用符の位置。 */
    size_t key_start;    /**< キーの文字列の先頭の位置 (引用符の次)。 */
    size_t key_end;      /**< キーの閉じの引用符の位置。 */
    size_t value_start;  /**< 値の先頭の位置。 */
    size_t value_end;    /**< 値の末尾の次の位置。 */
    size_t comma_pos;    /**< 値の後ろのコンマの位置。ない場合は POSITION_NONE。 */
} jsonc_member;

/** JSONC のオブジェクト 1 段の位置です。 */
typedef struct jsonc_object
{
    size_t open_pos;       /**< 開きの波かっこの位置。 */
    size_t close_pos;      /**< 閉じの波かっこの位置。 */
    jsonc_member *members; /**< メンバーの位置の配列 (所有)。 */
    size_t count;          /**< メンバーの数。 */
    size_t capacity;       /**< メンバーの配列の大きさ。 */
} jsonc_object;

/** set で指定されたキーと値 1 件です。 */
typedef struct key_assignment
{
    const char *key;  /**< キーの名前 (静的な文字列)。 */
    char *json_value; /**< JSON の字句に変換した値 (所有)。 */
} key_assignment;

/** 検査の誤りを受け取るコールバックの状態です。 */
typedef struct validate_state
{
    const char *target_key_path; /**< 対象のサービスの JSON Pointer (例: "/1001")。 */
    int64_t target_id;           /**< 対象のサービスの ID。 */
    size_t fatal_count;          /**< 置き換えを止める誤りの件数。 */
    size_t warning_count;        /**< 警告として出した誤りの件数。 */
    int output_failed;           /**< 標準エラーへの書き込みに失敗した場合に 1。 */
    int reserved;                /**< 明示的アラインメントです。0 を指定します。 */
} validate_state;

/**
 *  @brief          標準エラーをフラッシュし、成功したかを返します。
 *  @return         成功した場合は 1、失敗した場合は 0 を返します。
 */
static int flush_stderr_ok(void);

/**
 *  @brief          引数の検査の誤りを表示します。
 *  @param[in]      target   誤りの対象 (オプション名など)。
 *  @param[in]      message  誤りの理由の文。
 */
static void report_argument_error(const char *target, const char *message);

/**
 *  @brief          キーの名前から値の型を返します。
 *  @param[in]      key  キーの名前。
 *  @param[out]     name_out  一致した静的なキーの名前を格納するポインター。
 *  @return         VALUE_KIND_* のいずれか。知らないキーは 0 を返します。
 */
static int key_kind(const char *key, const char **name_out);

/**
 *  @brief          テキストの領域へ文字列を追加します。
 *  @param[in,out]  buf   追加先の領域。
 *  @param[in]      text  追加する文字列。
 *  @param[in]      len   追加する長さ [byte]。
 *  @return         成功した場合は 0、メモリ不足の場合は -1 を返します。
 */
static int buffer_append(text_buffer *buf, const char *text, size_t len);

/**
 *  @brief          テキストの領域へ NUL 終端文字列を追加します。
 *  @param[in,out]  buf   追加先の領域。
 *  @param[in]      text  追加する NUL 終端文字列。
 *  @return         成功した場合は 0、メモリ不足の場合は -1 を返します。
 */
static int buffer_append_str(text_buffer *buf, const char *text);

/**
 *  @brief          テキストの領域の一部を置き換えます。
 *  @param[in,out]  buf     対象の領域。
 *  @param[in]      start   置き換える範囲の先頭。
 *  @param[in]      end     置き換える範囲の末尾の次。
 *  @param[in]      insert  置き換え後の文字列。
 *  @param[in]      len     置き換え後の文字列の長さ [byte]。
 *  @return         成功した場合は 0、メモリ不足の場合は -1 を返します。
 */
static int buffer_splice(text_buffer *buf, size_t start, size_t end, const char *insert, size_t len);

/**
 *  @brief          テキストの領域を解放します。
 *  @param[in,out]  buf  解放する領域。
 */
static void buffer_dispose(text_buffer *buf);

/**
 *  @brief          値を JSON の文字列の字句へ変換して追加します。
 *  @param[in,out]  buf   追加先の領域。
 *  @param[in]      text  変換する文字列。
 *  @param[in]      len   変換する長さ [byte]。
 *  @return         成功した場合は 0、メモリ不足の場合は -1 を返します。
 */
static int append_json_string(text_buffer *buf, const char *text, size_t len);

/**
 *  @brief          コマンド ラインの値を、キーの型に従って JSON の字句へ変換します。
 *  @param[in]      kind   VALUE_KIND_* のいずれか。
 *  @param[in]      value  コマンド ラインの値。
 *  @param[out]     json_out  変換した字句 (cplat_free() で解放) を格納するポインター。
 *  @return         成功した場合は 0、値の書き方の誤りは 1、メモリ不足は -1 を返します。
 */
static int convert_value(int kind, const char *value, char **json_out);

/**
 *  @brief          空白とコメントを読み飛ばします。
 *  @param[in]      text  テキスト。
 *  @param[in]      len   テキストの長さ。
 *  @param[in,out]  pos   読む位置。
 *  @return         成功した場合は 0、閉じていないブロック コメントの場合は -1 を返します。
 */
static int skip_space_and_comments(const char *text, size_t len, size_t *pos);

/**
 *  @brief          文字列の字句を読み飛ばします。@p pos は開きの引用符を指します。
 *  @param[in]      text  テキスト。
 *  @param[in]      len   テキストの長さ。
 *  @param[in,out]  pos   読む位置。成功時は閉じの引用符の次を指します。
 *  @return         成功した場合は 0、閉じていない場合は -1 を返します。
 */
static int skip_string(const char *text, size_t len, size_t *pos);

/**
 *  @brief          値を 1 つ読み飛ばします。
 *  @param[in]      text   テキスト。
 *  @param[in]      len    テキストの長さ。
 *  @param[in,out]  pos    読む位置。
 *  @param[in]      depth  現在の入れ子の深さ。
 *  @return         成功した場合は 0、解析できない場合は -1 を返します。
 */
static int skip_value(const char *text, size_t len, size_t *pos, size_t depth);

/**
 *  @brief          オブジェクト 1 段のメンバーの位置を求めます。
 *  @param[in]      text      テキスト。
 *  @param[in]      len       テキストの長さ。
 *  @param[in]      open_pos  開きの波かっこの位置。
 *  @param[in]      depth     現在の入れ子の深さ。
 *  @param[out]     obj       結果。members が NULL でなければ位置を記録します。
 *  @return         成功した場合は 0、解析できない場合は -1、メモリ不足の場合は -2 を返します。
 */
static int scan_object(const char *text, size_t len, size_t open_pos, size_t depth, jsonc_object *obj);

/**
 *  @brief          最上位のオブジェクトの位置を求め、末尾に余分な内容がないことを確かめます。
 *  @param[in]      text  テキスト。
 *  @param[in]      len   テキストの長さ。
 *  @param[out]     obj   結果。
 *  @return         成功した場合は 0、解析できない場合は -1、メモリ不足の場合は -2 を返します。
 */
static int scan_root(const char *text, size_t len, jsonc_object *obj);

/**
 *  @brief          オブジェクトの位置の記録を解放します。
 *  @param[in,out]  obj  解放する記録。
 */
static void object_dispose(jsonc_object *obj);

/**
 *  @brief          キーが一致するメンバーを探します。
 *  @param[in]      text   テキスト。
 *  @param[in]      obj    探すオブジェクト。
 *  @param[in]      key    キー (エスケープを含まない文字列)。
 *  @param[out]     index_out  最初に一致したメンバーの番号。
 *  @return         一致した数を返します。
 */
static size_t find_member(const char *text, const jsonc_object *obj, const char *key, size_t *index_out);

/**
 *  @brief          位置を含む行の先頭の位置を返します。
 *  @param[in]      text  テキスト。
 *  @param[in]      pos   位置。
 *  @return         行の先頭の位置。
 */
static size_t line_start(const char *text, size_t pos);

/**
 *  @brief          行の先頭から位置の手前までが空白だけかを返します。
 *  @param[in]      text  テキスト。
 *  @param[in]      pos   位置。
 *  @return         空白だけなら 1、それ以外は 0 を返します。
 */
static int only_space_before(const char *text, size_t pos);

/**
 *  @brief          位置を含む行の先頭の空白の長さを返します。
 *  @param[in]      text  テキスト。
 *  @param[in]      pos   位置。
 *  @return         行頭の空白の長さ [byte]。
 */
static size_t line_indent_length(const char *text, size_t pos);

/**
 *  @brief          オブジェクトへ追加するメンバーの字下げを求めます。
 *  @param[in]      text  テキスト。
 *  @param[in]      obj   追加先のオブジェクト。
 *  @param[in]      unit  1 段の字下げ。
 *  @param[out]     out   字下げの文字列を追加する領域。
 *  @return         成功した場合は 0、メモリ不足の場合は -1 を返します。
 */
static int member_indent(const char *text, const jsonc_object *obj, const char *unit, text_buffer *out);

/**
 *  @brief          オブジェクトの末尾にメンバーを追加します。
 *  @param[in,out]  buf          対象のテキスト。
 *  @param[in]      obj          追加先のオブジェクト (buf の現在の内容の位置)。
 *  @param[in]      indent       メンバーの字下げ。
 *  @param[in]      member_text  追加するメンバーの字句 (`"key": value`)。
 *  @param[in]      nl           改行の文字列。
 *  @return         成功した場合は 0、メモリ不足の場合は -1 を返します。
 */
static int append_member(text_buffer *buf, const jsonc_object *obj, const char *indent, const char *member_text,
                         const char *nl);

/**
 *  @brief          オブジェクトのメンバーを取り除きます。
 *  @param[in,out]  buf    対象のテキスト。
 *  @param[in]      obj    対象のオブジェクト (buf の現在の内容の位置)。
 *  @param[in]      index  取り除くメンバーの番号。
 *  @return         成功した場合は 0、メモリ不足の場合は -1 を返します。
 */
static int remove_member(text_buffer *buf, const jsonc_object *obj, size_t index);

/**
 *  @brief          サービスのオブジェクトのキーに値を設定します (なければ追加します)。
 *  @param[in,out]  buf          対象のテキスト。
 *  @param[in]      value_start  サービスのオブジェクトの開きの波かっこの位置。
 *  @param[in]      unit         1 段の字下げ。
 *  @param[in]      key          キー。
 *  @param[in]      json_value   JSON の字句の値。
 *  @param[in]      nl           改行の文字列。
 *  @param[out]     changed      変更した場合に 1 を設定します。
 *  @return         EXIT_CODE_OK、EXIT_CODE_EXEC_FAILURE、EXIT_CODE_INVALID_CONFIG のいずれか。
 */
static int set_service_key(text_buffer *buf, size_t value_start, const char *unit, const char *key,
                           const char *json_value, const char *nl, int *changed);

/**
 *  @brief          最上位のメンバーの字下げから、1 段の字下げを求めます。
 *  @param[in]      text  テキスト。
 *  @param[in]      root  最上位のオブジェクト。
 *  @param[out]     out   1 段の字下げを追加する領域。
 *  @return         成功した場合は 0、メモリ不足の場合は -1 を返します。
 */
static int detect_indent_unit(const char *text, const jsonc_object *root, text_buffer *out);

/**
 *  @brief          ファイル全体を読み込みます。
 *  @param[in]      path     ファイルのパス。
 *  @param[out]     buf      読み込んだ内容。
 *  @param[out]     missing  ファイルがない場合に 1 を設定します。
 *  @return         成功 (不在を含む) の場合は 0、失敗の場合は -1 を返します。
 */
static int read_whole_file(const char *path, text_buffer *buf, int *missing);

/**
 *  @brief          検査の誤りを受け取り、置き換えを止める誤りかを判定して表示します。
 *  @param[in]      issue      誤りの内容。
 *  @param[in]      user_data  validate_state へのポインター。
 */
static void on_issue_cb(const potr_config_issue *issue, void *user_data);

/**
 *  @brief          一時ファイルに書き、検査と権限の引き継ぎの後に専用ファイルを置き換えます。
 *  @param[in]      trace_path     専用ファイルのパス。
 *  @param[in]      content        書き込む内容。
 *  @param[in]      security_path  所有者、グループ、権限の引き継ぎ元のパス。
 *  @param[in]      vstate         検査の状態。NULL の場合は検査しません。
 *  @return         EXIT_CODE_OK、EXIT_CODE_EXEC_FAILURE、EXIT_CODE_INVALID_CONFIG のいずれか。
 */
static int write_and_replace(const char *trace_path, const text_buffer *content, const char *security_path,
                             validate_state *vstate);

/**
 *  @brief          set の操作を内容へ適用します。
 *  @param[in,out]  buf          専用ファイルの内容。
 *  @param[in]      service_key  サービス ID の正規の 10 進表記。
 *  @param[in]      assignments  キーと値の配列。
 *  @param[in]      count        配列の要素数。
 *  @param[in]      nl           改行の文字列。
 *  @return         EXIT_CODE_OK、EXIT_CODE_EXEC_FAILURE、EXIT_CODE_INVALID_CONFIG のいずれか。
 */
static int apply_set(text_buffer *buf, const char *service_key, const key_assignment *assignments, size_t count,
                     const char *nl);

/**
 *  @brief          clear の操作を内容へ適用します。
 *  @param[in,out]  buf          専用ファイルの内容。
 *  @param[in]      service_key  サービス ID の正規の 10 進表記。NULL はすべてのサービスです。
 *  @param[out]     changed      変更した場合に 1 を設定します。
 *  @return         EXIT_CODE_OK、EXIT_CODE_EXEC_FAILURE、EXIT_CODE_INVALID_CONFIG のいずれか。
 */
static int apply_clear(text_buffer *buf, const char *service_key, int *changed);

/**
 *  @brief          disable の操作を内容へ適用します。
 *  @param[in,out]  buf          専用ファイルの内容。
 *  @param[in]      service_key  サービス ID の正規の 10 進表記。NULL はすべてのサービスです。
 *  @param[in]      nl           改行の文字列。
 *  @param[out]     changed      変更した場合に 1 を設定します。
 *  @return         EXIT_CODE_OK、EXIT_CODE_EXEC_FAILURE、EXIT_CODE_INVALID_CONFIG のいずれか。
 */
static int apply_disable(text_buffer *buf, const char *service_key, const char *nl, int *changed);

/**
 *  @brief          新しい専用ファイルの内容を作ります。
 *  @param[out]     buf          作った内容。
 *  @param[in]      service_key  サービス ID の正規の 10 進表記。
 *  @param[in]      assignments  キーと値の配列。
 *  @param[in]      count        配列の要素数。
 *  @return         成功した場合は 0、メモリ不足の場合は -1 を返します。
 */
static int build_new_file(text_buffer *buf, const char *service_key, const key_assignment *assignments, size_t count);

/**
 *  @brief          コマンドのエントリー ポイントです。
 *  @param[in]      argc  引数の数。
 *  @param[in]      argv  引数の配列。
 *  @return         終了コード。
 */
int main(int argc, char *argv[])
{
    int need_help = 0;
    int all_services = 0;
    const char *operation = NULL;
    const char *config_path = NULL;
    const char *trace_file = NULL;
    const char *service_text = NULL;
    const char *assignment_args[TRACE_KEY_COUNT];
    size_t assignment_arg_count = 0U;
    key_assignment assignments[TRACE_KEY_COUNT];
    size_t assignment_count = 0U;
    char service_key[32];
    int64_t service_id = 0;
    int is_set;
    int is_clear;
    int is_disable;
    int parse_result;
    char *trace_path = NULL;
    text_buffer content = {NULL, 0U, 0U};
    int missing = 0;
    int changed = 0;
    int result = EXIT_CODE_OK;
    const char *nl = "\n";
    size_t i;

    cplat_console_init();
    memset(assignments, 0, sizeof(assignments));
    memset(assignment_args, 0, sizeof(assignment_args));
    service_key[0] = '\0';

    if (cplat_argparser_init(argc, argv,
                             "トレース専用ファイルのうち、指定したサービスの記録設定を変更します。\n"
                             "操作は set (値の変更)、clear (項目の削除)、disable (記録の無効化) のいずれかです。") !=
        CPLAT_OK)
    {
        /* 診断の出力先がほかにないため、戻り値は明示的に破棄する。 */
        (void)fprintf(stderr, "引数の解析の準備に失敗しました。\n");
        (void)flush_stderr_ok();
        return EXIT_CODE_EXEC_FAILURE;
    }

    /* 登録の失敗は直後の cplat_argparser_get_register_error_count() でまとめて検査するため、戻り値は明示的に破棄する。 */
    (void)cplat_argparser_register_flag("-h", "--help", "使い方を表示して終了します。", &need_help);
    (void)cplat_argparser_register_option_string(NULL, "--config", "PATH",
                                                 "サービス設定のパス。専用ファイルのパスを導きます。", 0, &config_path);
    (void)cplat_argparser_register_option_string(NULL, "--trace-file", "PATH", "専用ファイルのパス。", 0, &trace_file);
    (void)cplat_argparser_register_option_string(NULL, "--service", "ID", "対象のサービスの ID。", 0, &service_text);
    (void)cplat_argparser_register_flag(NULL, "--all", "すべてのサービスを対象にします (clear と disable だけ)。",
                                        &all_services);
    (void)cplat_argparser_register_positional_string("operation", "操作 (set、clear、disable)。",
                                                     CPLAT_ARGPARSER_REQUIRED, &operation);
    (void)cplat_argparser_register_positional_string_array("KEY=VALUE", "set で変更するキーと値。", 0, assignment_args,
                                                           TRACE_KEY_COUNT, &assignment_arg_count);

    if (cplat_argparser_get_register_error_count() > 0)
    {
        /* 診断の出力先がほかにないため、出力の戻り値は明示的に破棄し、実行失敗の終了コードを返す。 */
        (void)cplat_argparser_print_register_error_messages(stderr);
        (void)flush_stderr_ok();
        return EXIT_CODE_EXEC_FAILURE;
    }

    parse_result = cplat_argparser_parse();

    if (need_help != 0)
    {
        if (cplat_argparser_print_usage(stdout) != CPLAT_OK || fflush(stdout) != 0 || ferror(stdout) != 0)
        {
            /* 標準出力の失敗後に診断を書くため、戻り値は明示的に破棄する。 */
            (void)fprintf(stderr, "エラー: 使い方を標準出力へ書き込めませんでした。\n");
            (void)flush_stderr_ok();
            return EXIT_CODE_EXEC_FAILURE;
        }

        return EXIT_CODE_OK;
    }

    if (parse_result != CPLAT_OK)
    {
        /* 解析エラーの表示後はそのまま実行失敗として終了するため、出力関数の戻り値は明示的に破棄する。 */
        (void)cplat_argparser_print_error_messages(stderr);
        (void)cplat_argparser_print_usage(stderr);
        (void)flush_stderr_ok();
        return EXIT_CODE_EXEC_FAILURE;
    }

    is_set = (strcmp(operation, "set") == 0) ? 1 : 0;
    is_clear = (strcmp(operation, "clear") == 0) ? 1 : 0;
    is_disable = (strcmp(operation, "disable") == 0) ? 1 : 0;

    if (is_set == 0 && is_clear == 0 && is_disable == 0)
    {
        report_argument_error("operation", "operation must be set, clear, or disable");
        return EXIT_CODE_EXEC_FAILURE;
    }

    if ((config_path == NULL) == (trace_file == NULL))
    {
        report_argument_error("--config", "specify exactly one of '--config' and '--trace-file'");
        return EXIT_CODE_EXEC_FAILURE;
    }

    if (is_set != 0)
    {
        if (all_services != 0)
        {
            report_argument_error("--all", "'--all' cannot be used with set");
            return EXIT_CODE_EXEC_FAILURE;
        }

        if (service_text == NULL)
        {
            report_argument_error("--service", "set requires '--service'");
            return EXIT_CODE_EXEC_FAILURE;
        }

        if (assignment_arg_count == 0U)
        {
            report_argument_error("KEY=VALUE", "set requires at least one KEY=VALUE");
            return EXIT_CODE_EXEC_FAILURE;
        }
    }
    else
    {
        if ((service_text == NULL) == (all_services == 0))
        {
            report_argument_error("--service", "specify exactly one of '--service' and '--all'");
            return EXIT_CODE_EXEC_FAILURE;
        }

        if (assignment_arg_count != 0U)
        {
            report_argument_error("KEY=VALUE", "KEY=VALUE can be used only with set");
            return EXIT_CODE_EXEC_FAILURE;
        }
    }

    if (service_text != NULL)
    {
        if (cplat_parse_int64(&service_id, service_text, 10) != CPLAT_OK)
        {
            report_argument_error("--service", "service id must be a decimal int64");
            return EXIT_CODE_EXEC_FAILURE;
        }

        (void)snprintf(service_key, sizeof(service_key), "%" PRId64, service_id);

        if (strcmp(service_key, service_text) != 0)
        {
            report_argument_error("--service", "service id must be written in canonical decimal form");
            return EXIT_CODE_EXEC_FAILURE;
        }
    }

    /* KEY=VALUE を、キーの型に従って JSON の字句へ変換する。 */
    for (i = 0U; i < assignment_arg_count; i++)
    {
        const char *arg = assignment_args[i];
        const char *eq = strchr(arg, '=');
        char key_buf[32];
        size_t key_len;
        const char *key_name = NULL;
        int kind;
        int conv;
        size_t j;

        if (eq == NULL)
        {
            report_argument_error(arg, "argument must be KEY=VALUE");
            result = EXIT_CODE_EXEC_FAILURE;
            break;
        }

        key_len = (size_t)(eq - arg);
        if (key_len == 0U || key_len >= sizeof(key_buf))
        {
            report_argument_error(arg, "unknown key");
            result = EXIT_CODE_EXEC_FAILURE;
            break;
        }

        memcpy(key_buf, arg, key_len);
        key_buf[key_len] = '\0';
        kind = key_kind(key_buf, &key_name);

        if (kind == 0)
        {
            report_argument_error(arg, "unknown key");
            result = EXIT_CODE_EXEC_FAILURE;
            break;
        }

        for (j = 0U; j < assignment_count; j++)
        {
            if (assignments[j].key == key_name)
            {
                break;
            }
        }

        if (j < assignment_count)
        {
            report_argument_error(arg, "the same key is specified more than once");
            result = EXIT_CODE_EXEC_FAILURE;
            break;
        }

        conv = convert_value(kind, eq + 1, &assignments[assignment_count].json_value);
        if (conv != 0)
        {
            if (conv < 0)
            {
                (void)fprintf(stderr, "エラー: メモリを確保できませんでした。\n");
                (void)flush_stderr_ok();
            }
            else
            {
                report_argument_error(arg, "invalid value for the key");
            }

            result = EXIT_CODE_EXEC_FAILURE;
            break;
        }

        assignments[assignment_count].key = key_name;
        assignment_count++;
    }

    if (result == EXIT_CODE_OK)
    {
        if (trace_file != NULL)
        {
            trace_path = cplat_strdup(trace_file);
            if (trace_path == NULL)
            {
                (void)fprintf(stderr, "エラー: メモリを確保できませんでした。\n");
                result = EXIT_CODE_EXEC_FAILURE;
            }
        }
        else if (potr_trace_config_path_derive(config_path, &trace_path) != POTR_OK)
        {
            (void)fprintf(stderr, "エラー: 専用ファイルのパスを導けません: %s\n", config_path);
            result = EXIT_CODE_EXEC_FAILURE;
        }
    }

    if (result == EXIT_CODE_OK && read_whole_file(trace_path, &content, &missing) != 0)
    {
        (void)fprintf(stderr, "エラー: 専用ファイルを読み取れません: %s\n", trace_path);
        result = EXIT_CODE_EXEC_FAILURE;
    }

    if (result == EXIT_CODE_OK && missing != 0)
    {
        if (is_set == 0)
        {
            /* clear と disable は、専用ファイルがなければ何もしない。 */
            (void)printf("変更はありません: %s\n", trace_path);
        }
        else if (trace_file != NULL)
        {
            (void)fprintf(stderr, "エラー: 専用ファイルがありません (引き継ぎ元がないため作成しません): %s\n",
                          trace_path);
            result = EXIT_CODE_EXEC_FAILURE;
        }
        else if (build_new_file(&content, service_key, assignments, assignment_count) != 0)
        {
            (void)fprintf(stderr, "エラー: メモリを確保できませんでした。\n");
            result = EXIT_CODE_EXEC_FAILURE;
        }
        else
        {
            changed = 1;
        }
    }
    else if (result == EXIT_CODE_OK)
    {
        if (strstr(content.data, "\r\n") != NULL)
        {
            nl = "\r\n";
        }

        if (is_set != 0)
        {
            result = apply_set(&content, service_key, assignments, assignment_count, nl);
            changed = 1;
        }
        else if (is_clear != 0)
        {
            result = apply_clear(&content, (all_services != 0) ? NULL : service_key, &changed);
        }
        else
        {
            result = apply_disable(&content, (all_services != 0) ? NULL : service_key, nl, &changed);
        }

        if (result == EXIT_CODE_OK && changed == 0)
        {
            (void)printf("変更はありません: %s\n", trace_path);
        }
    }

    if (result == EXIT_CODE_OK && changed != 0)
    {
        validate_state vstate;
        char target_key_path[40];

        memset(&vstate, 0, sizeof(vstate));
        (void)snprintf(target_key_path, sizeof(target_key_path), "/%s", service_key);
        vstate.target_key_path = target_key_path;
        vstate.target_id = service_id;

        result = write_and_replace(trace_path, &content, (missing != 0) ? config_path : trace_path,
                                   (is_set != 0) ? &vstate : NULL);

        if (result == EXIT_CODE_OK)
        {
            (void)printf("更新しました: %s\n", trace_path);
        }
    }

    if (fflush(stdout) != 0 || ferror(stdout) != 0)
    {
        if (result == EXIT_CODE_OK)
        {
            result = EXIT_CODE_EXEC_FAILURE;
        }
    }

    if (flush_stderr_ok() == 0 && result == EXIT_CODE_OK)
    {
        result = EXIT_CODE_EXEC_FAILURE;
    }

    for (i = 0U; i < assignment_count; i++)
    {
        cplat_free(assignments[i].json_value);
    }

    buffer_dispose(&content);
    potr_trace_config_path_free(trace_path);
    return result;
}

/* Doxygen コメントは、宣言に記載 */

static int flush_stderr_ok(void)
{
    return (fflush(stderr) == 0 && ferror(stderr) == 0) ? 1 : 0;
}

/* Doxygen コメントは、宣言に記載 */

static void report_argument_error(const char *target, const char *message)
{
    /* 複製に失敗しても結果コードが記録され、既定の文で表示して終了するため、戻り値は明示的に破棄する。 */
    (void)cplat_argparser_set_validation_error(CPLAT_ERR_INVALID_ARGUMENT, target, message);

    /* 診断の表示後はそのまま実行失敗として終了するため、出力関数の戻り値は明示的に破棄する。 */
    (void)cplat_argparser_print_error_messages(stderr);
    (void)cplat_argparser_print_usage(stderr);
    (void)flush_stderr_ok();
}

/* Doxygen コメントは、宣言に記載 */

static int key_kind(const char *key, const char **name_out)
{
    static const char *const bool_keys[] = {"enabled", "plaintext"};
    static const char *const integer_keys[] = {"head_bytes", "file_size_limit", "generations", "buffer_limit"};
    static const char *const string_keys[] = {"verbosity", "output_dir"};
    static const char *const array_key = "allow_body_types";
    size_t i;

    for (i = 0U; i < sizeof(bool_keys) / sizeof(bool_keys[0]); i++)
    {
        if (strcmp(key, bool_keys[i]) == 0)
        {
            *name_out = bool_keys[i];
            return VALUE_KIND_BOOL;
        }
    }

    for (i = 0U; i < sizeof(integer_keys) / sizeof(integer_keys[0]); i++)
    {
        if (strcmp(key, integer_keys[i]) == 0)
        {
            *name_out = integer_keys[i];
            return VALUE_KIND_INTEGER;
        }
    }

    for (i = 0U; i < sizeof(string_keys) / sizeof(string_keys[0]); i++)
    {
        if (strcmp(key, string_keys[i]) == 0)
        {
            *name_out = string_keys[i];
            return VALUE_KIND_STRING;
        }
    }

    if (strcmp(key, array_key) == 0)
    {
        *name_out = array_key;
        return VALUE_KIND_STRING_ARRAY;
    }

    return 0;
}

/* Doxygen コメントは、宣言に記載 */

static int buffer_append(text_buffer *buf, const char *text, size_t len)
{
    return buffer_splice(buf, buf->length, buf->length, text, len);
}

/* Doxygen コメントは、宣言に記載 */

static int buffer_append_str(text_buffer *buf, const char *text)
{
    return buffer_append(buf, text, strlen(text));
}

/* Doxygen コメントは、宣言に記載 */

static int buffer_splice(text_buffer *buf, size_t start, size_t end, const char *insert, size_t len)
{
    size_t new_length = buf->length - (end - start) + len;

    if (new_length + 1U > buf->capacity)
    {
        size_t new_capacity = (buf->capacity == 0U) ? 256U : buf->capacity;
        char *grown;

        while (new_capacity < new_length + 1U)
        {
            new_capacity *= 2U;
        }

        grown = (char *)cplat_realloc(buf->data, new_capacity, 1U);
        if (grown == NULL)
        {
            return -1;
        }

        buf->data = grown;
        buf->capacity = new_capacity;
    }

    if (buf->length > 0U || end > 0U)
    {
        memmove(buf->data + start + len, buf->data + end, buf->length - end);
    }

    if (len > 0U)
    {
        memcpy(buf->data + start, insert, len);
    }

    buf->length = new_length;
    buf->data[new_length] = '\0';
    return 0;
}

/* Doxygen コメントは、宣言に記載 */

static void buffer_dispose(text_buffer *buf)
{
    cplat_free(buf->data);
    buf->data = NULL;
    buf->length = 0U;
    buf->capacity = 0U;
}

/* Doxygen コメントは、宣言に記載 */

static int append_json_string(text_buffer *buf, const char *text, size_t len)
{
    size_t i;

    if (buffer_append(buf, "\"", 1U) != 0)
    {
        return -1;
    }

    for (i = 0U; i < len; i++)
    {
        unsigned char c = (unsigned char)text[i];
        char escaped[8];
        int ret;

        if (c == '"')
        {
            ret = buffer_append(buf, "\\\"", 2U);
        }
        else if (c == '\\')
        {
            ret = buffer_append(buf, "\\\\", 2U);
        }
        else if (c < 0x20U)
        {
            (void)snprintf(escaped, sizeof(escaped), "\\u%04x", (unsigned int)c);
            ret = buffer_append_str(buf, escaped);
        }
        else
        {
            ret = buffer_append(buf, &text[i], 1U);
        }

        if (ret != 0)
        {
            return -1;
        }
    }

    return buffer_append(buf, "\"", 1U);
}

/* Doxygen コメントは、宣言に記載 */

static int convert_value(int kind, const char *value, char **json_out)
{
    text_buffer out = {NULL, 0U, 0U};
    int ret = 0;

    *json_out = NULL;

    if (kind == VALUE_KIND_BOOL)
    {
        if (strcmp(value, "true") != 0 && strcmp(value, "false") != 0)
        {
            return 1;
        }

        ret = buffer_append_str(&out, value);
    }
    else if (kind == VALUE_KIND_INTEGER)
    {
        uint64_t parsed = 0U;
        size_t i;

        /* JSON の数値として正しい 10 進の非負整数だけを受け付ける (先頭の 0、符号、空を拒否する)。 */
        if (value[0] == '\0' || (value[0] == '0' && value[1] != '\0'))
        {
            return 1;
        }

        for (i = 0U; value[i] != '\0'; i++)
        {
            if (value[i] < '0' || value[i] > '9')
            {
                return 1;
            }
        }

        if (cplat_parse_uint64(&parsed, value, 10) != CPLAT_OK)
        {
            return 1;
        }

        ret = buffer_append_str(&out, value);
    }
    else if (kind == VALUE_KIND_STRING)
    {
        ret = append_json_string(&out, value, strlen(value));
    }
    else
    {
        const char *p = value;

        ret = buffer_append(&out, "[", 1U);

        while (ret == 0 && *value != '\0')
        {
            const char *comma = strchr(p, ',');
            size_t item_len = (comma != NULL) ? (size_t)(comma - p) : strlen(p);

            if (p != value)
            {
                ret = buffer_append(&out, ", ", 2U);
            }

            if (ret == 0)
            {
                ret = append_json_string(&out, p, item_len);
            }

            if (comma == NULL)
            {
                break;
            }

            p = comma + 1;
        }

        if (ret == 0)
        {
            ret = buffer_append(&out, "]", 1U);
        }
    }

    if (ret != 0)
    {
        buffer_dispose(&out);
        return -1;
    }

    *json_out = out.data;
    return 0;
}

/* Doxygen コメントは、宣言に記載 */

static int skip_space_and_comments(const char *text, size_t len, size_t *pos)
{
    size_t p = *pos;

    while (p < len)
    {
        char c = text[p];

        if (c == ' ' || c == '\t' || c == '\r' || c == '\n')
        {
            p++;
        }
        else if (c == '/' && p + 1U < len && text[p + 1U] == '/')
        {
            while (p < len && text[p] != '\n')
            {
                p++;
            }
        }
        else if (c == '/' && p + 1U < len && text[p + 1U] == '*')
        {
            p += 2U;

            while (p + 1U < len && !(text[p] == '*' && text[p + 1U] == '/'))
            {
                p++;
            }

            if (p + 1U >= len)
            {
                return -1;
            }

            p += 2U;
        }
        else
        {
            break;
        }
    }

    *pos = p;
    return 0;
}

/* Doxygen コメントは、宣言に記載 */

static int skip_string(const char *text, size_t len, size_t *pos)
{
    size_t p = *pos + 1U;

    while (p < len)
    {
        if (text[p] == '\\')
        {
            p += 2U;
        }
        else if (text[p] == '"')
        {
            *pos = p + 1U;
            return 0;
        }
        else if (text[p] == '\n')
        {
            return -1;
        }
        else
        {
            p++;
        }
    }

    return -1;
}

/* Doxygen コメントは、宣言に記載 */

static int skip_value(const char *text, size_t len, size_t *pos, size_t depth)
{
    size_t p = *pos;

    if (p >= len)
    {
        return -1;
    }

    if (text[p] == '"')
    {
        if (skip_string(text, len, &p) != 0)
        {
            return -1;
        }
    }
    else if (text[p] == '{')
    {
        jsonc_object nested;

        /* 入れ子のオブジェクトは位置を記録しない (capacity を SIZE_MAX にする)。 */
        memset(&nested, 0, sizeof(nested));
        nested.capacity = SIZE_MAX;

        if (scan_object(text, len, p, depth + 1U, &nested) != 0)
        {
            return -1;
        }

        p = nested.close_pos + 1U;
    }
    else if (text[p] == '[')
    {
        if (depth + 1U > JSONC_DEPTH_MAX)
        {
            return -1;
        }

        p++;

        for (;;)
        {
            if (skip_space_and_comments(text, len, &p) != 0 || p >= len)
            {
                return -1;
            }

            if (text[p] == ']')
            {
                p++;
                break;
            }

            if (skip_value(text, len, &p, depth + 1U) != 0 || skip_space_and_comments(text, len, &p) != 0 || p >= len)
            {
                return -1;
            }

            if (text[p] == ',')
            {
                p++;
            }
            else if (text[p] != ']')
            {
                return -1;
            }
        }
    }
    else
    {
        size_t start = p;

        /* 数値と true、false、null は、区切りの文字までを 1 つの字句として読む。内容は検査で確かめる。 */
        while (p < len && strchr(" \t\r\n,}]/", text[p]) == NULL)
        {
            p++;
        }

        if (p == start)
        {
            return -1;
        }
    }

    *pos = p;
    return 0;
}

/* Doxygen コメントは、宣言に記載 */

static int scan_object(const char *text, size_t len, size_t open_pos, size_t depth, jsonc_object *obj)
{
    size_t p = open_pos + 1U;

    if (depth > JSONC_DEPTH_MAX)
    {
        return -1;
    }

    obj->open_pos = open_pos;
    obj->count = 0U;

    for (;;)
    {
        jsonc_member member;

        if (skip_space_and_comments(text, len, &p) != 0 || p >= len)
        {
            return -1;
        }

        if (text[p] == '}')
        {
            obj->close_pos = p;
            return 0;
        }

        if (text[p] != '"')
        {
            return -1;
        }

        member.member_start = p;
        member.key_start = p + 1U;

        if (skip_string(text, len, &p) != 0)
        {
            return -1;
        }

        member.key_end = p - 1U;

        if (skip_space_and_comments(text, len, &p) != 0 || p >= len || text[p] != ':')
        {
            return -1;
        }

        p++;

        if (skip_space_and_comments(text, len, &p) != 0)
        {
            return -1;
        }

        member.value_start = p;

        if (skip_value(text, len, &p, depth) != 0)
        {
            return -1;
        }

        member.value_end = p;

        if (skip_space_and_comments(text, len, &p) != 0 || p >= len)
        {
            return -1;
        }

        if (text[p] == ',')
        {
            member.comma_pos = p;
            p++;
        }
        else if (text[p] == '}')
        {
            member.comma_pos = POSITION_NONE;
        }
        else
        {
            return -1;
        }

        if (obj->capacity != SIZE_MAX)
        {
            if (obj->count == obj->capacity)
            {
                size_t new_capacity = (obj->capacity == 0U) ? 8U : obj->capacity * 2U;
                jsonc_member *grown =
                    (jsonc_member *)cplat_realloc(obj->members, new_capacity, sizeof(jsonc_member));

                if (grown == NULL)
                {
                    return -2;
                }

                obj->members = grown;
                obj->capacity = new_capacity;
            }

            obj->members[obj->count] = member;
        }

        obj->count++;
    }
}

/* Doxygen コメントは、宣言に記載 */

static int scan_root(const char *text, size_t len, jsonc_object *obj)
{
    size_t p = 0U;
    int ret;

    /* 位置の記録の配列は再利用する。count と位置は scan_object() が設定し直す。 */
    if (skip_space_and_comments(text, len, &p) != 0 || p >= len || text[p] != '{')
    {
        return -1;
    }

    ret = scan_object(text, len, p, 1U, obj);
    if (ret != 0)
    {
        return ret;
    }

    p = obj->close_pos + 1U;

    if (skip_space_and_comments(text, len, &p) != 0 || p != len)
    {
        return -1;
    }

    return 0;
}

/* Doxygen コメントは、宣言に記載 */

static void object_dispose(jsonc_object *obj)
{
    if (obj->capacity != SIZE_MAX)
    {
        cplat_free(obj->members);
    }

    memset(obj, 0, sizeof(*obj));
}

/* Doxygen コメントは、宣言に記載 */

static size_t find_member(const char *text, const jsonc_object *obj, const char *key, size_t *index_out)
{
    size_t key_len = strlen(key);
    size_t found = 0U;
    size_t i;

    for (i = 0U; i < obj->count; i++)
    {
        const jsonc_member *m = &obj->members[i];

        if (m->key_end - m->key_start == key_len && memcmp(text + m->key_start, key, key_len) == 0)
        {
            if (found == 0U)
            {
                *index_out = i;
            }

            found++;
        }
    }

    return found;
}

/* Doxygen コメントは、宣言に記載 */

static size_t line_start(const char *text, size_t pos)
{
    while (pos > 0U && text[pos - 1U] != '\n')
    {
        pos--;
    }

    return pos;
}

/* Doxygen コメントは、宣言に記載 */

static int only_space_before(const char *text, size_t pos)
{
    size_t p;

    for (p = line_start(text, pos); p < pos; p++)
    {
        if (text[p] != ' ' && text[p] != '\t')
        {
            return 0;
        }
    }

    return 1;
}

/* Doxygen コメントは、宣言に記載 */

static size_t line_indent_length(const char *text, size_t pos)
{
    size_t start = line_start(text, pos);
    size_t p = start;

    while (text[p] == ' ' || text[p] == '\t')
    {
        p++;
    }

    return p - start;
}

/* Doxygen コメントは、宣言に記載 */

static int member_indent(const char *text, const jsonc_object *obj, const char *unit, text_buffer *out)
{
    size_t open_line;

    if (obj->count > 0U)
    {
        const jsonc_member *last = &obj->members[obj->count - 1U];

        if (only_space_before(text, last->member_start) != 0)
        {
            return buffer_append(out, text + line_start(text, last->member_start),
                                 last->member_start - line_start(text, last->member_start));
        }
    }

    open_line = line_start(text, obj->open_pos);

    if (buffer_append(out, text + open_line, line_indent_length(text, obj->open_pos)) != 0)
    {
        return -1;
    }

    return buffer_append_str(out, unit);
}

/* Doxygen コメントは、宣言に記載 */

static int append_member(text_buffer *buf, const jsonc_object *obj, const char *indent, const char *member_text,
                         const char *nl)
{
    text_buffer insert = {NULL, 0U, 0U};
    size_t insert_pos;
    int ret = 0;

    if (only_space_before(buf->data, obj->close_pos) != 0 && line_start(buf->data, obj->close_pos) > obj->open_pos)
    {
        /* 閉じの波かっこが行頭にある場合は、その行の前に 1 行を加える。 */
        insert_pos = line_start(buf->data, obj->close_pos);
        ret |= buffer_append_str(&insert, indent);
        ret |= buffer_append_str(&insert, member_text);
        ret |= buffer_append_str(&insert, nl);
    }
    else
    {
        /* 閉じの波かっこが内容と同じ行にある場合は、直前で改行し、閉じの波かっこを開きの行の字下げにそろえる。 */
        insert_pos = obj->close_pos;
        ret |= buffer_append_str(&insert, nl);
        ret |= buffer_append_str(&insert, indent);
        ret |= buffer_append_str(&insert, member_text);
        ret |= buffer_append_str(&insert, nl);
        ret |= buffer_append(&insert, buf->data + line_start(buf->data, obj->open_pos),
                             line_indent_length(buf->data, obj->open_pos));
    }

    if (ret == 0)
    {
        ret = buffer_splice(buf, insert_pos, insert_pos, insert.data, insert.length);
    }

    /* 後ろの位置から先に書き換えるため、コンマは追加の後に補う (前の位置は変わらない)。 */
    if (ret == 0 && obj->count > 0U && obj->members[obj->count - 1U].comma_pos == POSITION_NONE)
    {
        size_t comma_at = obj->members[obj->count - 1U].value_end;

        ret = buffer_splice(buf, comma_at, comma_at, ",", 1U);
    }

    buffer_dispose(&insert);
    return (ret == 0) ? 0 : -1;
}

/* Doxygen コメントは、宣言に記載 */

static int remove_member(text_buffer *buf, const jsonc_object *obj, size_t index)
{
    const jsonc_member *m = &obj->members[index];
    size_t start = m->member_start;
    size_t end = (m->comma_pos != POSITION_NONE) ? m->comma_pos + 1U : m->value_end;
    size_t p = end;

    /* メンバーだけの行は、行ごと取り除く。 */
    while (p < buf->length && (buf->data[p] == ' ' || buf->data[p] == '\t' || buf->data[p] == '\r'))
    {
        p++;
    }

    if (only_space_before(buf->data, start) != 0 && (p == buf->length || buf->data[p] == '\n'))
    {
        start = line_start(buf->data, start);
        end = (p < buf->length) ? p + 1U : p;
    }

    if (buffer_splice(buf, start, end, "", 0U) != 0)
    {
        return -1;
    }

    /* 最後のメンバーを取り除いた場合は、前のメンバーのコンマも取り除く。 */
    if (m->comma_pos == POSITION_NONE && index > 0U && obj->members[index - 1U].comma_pos != POSITION_NONE)
    {
        size_t comma_at = obj->members[index - 1U].comma_pos;

        if (buffer_splice(buf, comma_at, comma_at + 1U, "", 0U) != 0)
        {
            return -1;
        }
    }

    return 0;
}

/* Doxygen コメントは、宣言に記載 */

static int set_service_key(text_buffer *buf, size_t value_start, const char *unit, const char *key,
                           const char *json_value, const char *nl, int *changed)
{
    jsonc_object svc;
    size_t index = 0U;
    size_t found;
    int ret;

    memset(&svc, 0, sizeof(svc));
    ret = scan_object(buf->data, buf->length, value_start, 2U, &svc);

    if (ret != 0)
    {
        object_dispose(&svc);
        return (ret == -2) ? EXIT_CODE_EXEC_FAILURE : EXIT_CODE_INVALID_CONFIG;
    }

    found = find_member(buf->data, &svc, key, &index);

    if (found > 1U)
    {
        (void)fprintf(stderr, "エラー: キーが重複しています: %s\n", key);
        object_dispose(&svc);
        return EXIT_CODE_INVALID_CONFIG;
    }

    if (found == 1U)
    {
        const jsonc_member *m = &svc.members[index];
        size_t value_len = strlen(json_value);

        if (m->value_end - m->value_start != value_len ||
            memcmp(buf->data + m->value_start, json_value, value_len) != 0)
        {
            ret = buffer_splice(buf, m->value_start, m->value_end, json_value, value_len);
            *changed = 1;
        }
    }
    else
    {
        text_buffer indent = {NULL, 0U, 0U};
        text_buffer member_text = {NULL, 0U, 0U};

        ret = member_indent(buf->data, &svc, unit, &indent);
        ret |= append_json_string(&member_text, key, strlen(key));
        ret |= buffer_append_str(&member_text, ": ");
        ret |= buffer_append_str(&member_text, json_value);

        if (ret == 0)
        {
            ret = append_member(buf, &svc, indent.data, member_text.data, nl);
        }

        buffer_dispose(&indent);
        buffer_dispose(&member_text);
        *changed = 1;
    }

    object_dispose(&svc);

    if (ret != 0)
    {
        (void)fprintf(stderr, "エラー: メモリを確保できませんでした。\n");
        return EXIT_CODE_EXEC_FAILURE;
    }

    return EXIT_CODE_OK;
}

/* Doxygen コメントは、宣言に記載 */

static int detect_indent_unit(const char *text, const jsonc_object *root, text_buffer *out)
{
    if (root->count > 0U && only_space_before(text, root->members[0].member_start) != 0)
    {
        size_t member_indent_len = line_indent_length(text, root->members[0].member_start);
        size_t open_indent_len = line_indent_length(text, root->open_pos);

        if (member_indent_len > open_indent_len)
        {
            return buffer_append(out, text + line_start(text, root->members[0].member_start) + open_indent_len,
                                 member_indent_len - open_indent_len);
        }
    }

    return buffer_append_str(out, "  ");
}

/* Doxygen コメントは、宣言に記載 */

static int read_whole_file(const char *path, text_buffer *buf, int *missing)
{
    cplat_file file;
    cplat_error err;
    size_t size = 0U;
    size_t total = 0U;
    int ret;

    *missing = 0;
    cplat_file_init(&file);

    ret = cplat_file_open(&file, path, CPLAT_FILE_OPEN_READ, &err);
    if (ret == CPLAT_ERR_NOT_FOUND)
    {
        *missing = 1;
        return 0;
    }

    if (ret != CPLAT_OK)
    {
        return -1;
    }

    ret = cplat_file_get_size(&file, &size, &err);

    if (ret == CPLAT_OK)
    {
        buf->data = (char *)cplat_malloc(size + 1U);
        if (buf->data == NULL)
        {
            ret = CPLAT_ERR_OUT_OF_MEMORY;
        }
        else
        {
            buf->capacity = size + 1U;
        }
    }

    while (ret == CPLAT_OK && total < size)
    {
        size_t got = 0U;

        ret = cplat_file_read(&file, buf->data + total, size - total, &got, &err);
        if (ret == CPLAT_OK && got == 0U)
        {
            break;
        }

        total += got;
    }

    /* 読み取りだけのため、閉じる失敗は読み取りの結果に影響しない。戻り値は明示的に破棄する。 */
    (void)cplat_file_close(&file, &err);

    if (ret != CPLAT_OK)
    {
        buffer_dispose(buf);
        return -1;
    }

    buf->length = total;
    buf->data[total] = '\0';

    if (strlen(buf->data) != total)
    {
        /* 内容に NUL を含むファイルは、テキストとして扱えないため失敗にする。 */
        buffer_dispose(buf);
        return -1;
    }

    return 0;
}

/* Doxygen コメントは、宣言に記載 */

static void on_issue_cb(const potr_config_issue *issue, void *user_data)
{
    validate_state *state = (validate_state *)user_data;
    int fatal = 0;
    size_t target_len = strlen(state->target_key_path);

    /* ルートと構文の誤り、対象のサービスの項目とそのキーの誤りは、置き換えを止める。 */
    if (issue->key_path[0] == '\0' || (issue->has_service_id != 0 && issue->service_id == state->target_id) ||
        (strncmp(issue->key_path, state->target_key_path, target_len) == 0 &&
         (issue->key_path[target_len] == '\0' || issue->key_path[target_len] == '/')))
    {
        fatal = 1;
    }

    if (fatal != 0)
    {
        state->fatal_count++;
    }
    else
    {
        state->warning_count++;
    }

    if (fprintf(stderr, "%s: %s: %s%s%s%s\n", (fatal != 0) ? "エラー" : "警告",
                (issue->key_path[0] != '\0') ? issue->key_path : "/", issue->message,
                (issue->expected != NULL) ? " (expected: " : "", (issue->expected != NULL) ? issue->expected : "",
                (issue->expected != NULL) ? ")" : "") < 0)
    {
        state->output_failed = 1;
    }
}

/* Doxygen コメントは、宣言に記載 */

static int write_and_replace(const char *trace_path, const text_buffer *content, const char *security_path,
                             validate_state *vstate)
{
    text_buffer temp_path = {NULL, 0U, 0U};
    cplat_file file;
    cplat_error err;
    unsigned int attempt;
    size_t base_len;
    int opened = 0;
    int ret;
    int result = EXIT_CODE_OK;

    cplat_file_init(&file);

    if (buffer_append_str(&temp_path, trace_path) != 0)
    {
        (void)fprintf(stderr, "エラー: メモリを確保できませんでした。\n");
        return EXIT_CODE_EXEC_FAILURE;
    }

    base_len = temp_path.length;

    /* 同じディレクトリに、ほかと衝突しない一時ファイルを作る。作成時から実行ユーザーだけに読み書きを許す。 */
    for (attempt = 0U; attempt < TEMP_NAME_ATTEMPTS; attempt++)
    {
        char suffix[16];

        (void)snprintf(suffix, sizeof(suffix), ".tmp%u", attempt);
        temp_path.length = base_len;
        temp_path.data[base_len] = '\0';

        if (buffer_append_str(&temp_path, suffix) != 0)
        {
            break;
        }

        ret = cplat_file_open(&file, temp_path.data,
                              CPLAT_FILE_OPEN_WRITE | CPLAT_FILE_OPEN_CREATE | CPLAT_FILE_OPEN_CREATE_NEW |
                                  CPLAT_FILE_OPEN_OWNER_ONLY,
                              &err);
        if (ret == CPLAT_OK)
        {
            opened = 1;
            break;
        }

        if (cplat_access(temp_path.data, CPLAT_ACCESS_FMT_F_OK, NULL) != 0)
        {
            /* 名前の衝突ではない失敗は、名前を変えても解消しない。 */
            break;
        }
    }

    if (opened == 0)
    {
        (void)fprintf(stderr, "エラー: 一時ファイルを作成できません: %s\n", trace_path);
        buffer_dispose(&temp_path);
        return EXIT_CODE_EXEC_FAILURE;
    }

    ret = cplat_file_write(&file, content->data, content->length, &err);
    if (ret == CPLAT_OK)
    {
        ret = cplat_file_flush(&file, &err);
    }

    if (cplat_file_close(&file, &err) != CPLAT_OK && ret == CPLAT_OK)
    {
        ret = CPLAT_ERR_UNKNOWN;
    }

    if (ret != CPLAT_OK)
    {
        (void)fprintf(stderr, "エラー: 一時ファイルに書き込めません: %s\n", temp_path.data);
        result = EXIT_CODE_EXEC_FAILURE;
    }

    if (result == EXIT_CODE_OK && vstate != NULL)
    {
        potr_config_validate_options opts;

        memset(&opts, 0, sizeof(opts));
        opts.on_issue = on_issue_cb;
        opts.user_data = vstate;

        ret = potr_trace_config_validate_file(temp_path.data, &opts, NULL);

        if (ret != POTR_OK && ret != POTR_ERR_INVALID_CONFIG)
        {
            (void)fprintf(stderr, "エラー: 変更後の内容を検査できません。\n");
            result = EXIT_CODE_EXEC_FAILURE;
        }
        else if (vstate->fatal_count > 0U)
        {
            (void)fprintf(stderr, "エラー: 変更後の内容に誤りがあるため、置き換えません: %s\n", trace_path);
            result = EXIT_CODE_INVALID_CONFIG;
        }
    }

    if (result == EXIT_CODE_OK && cplat_file_copy_security(security_path, temp_path.data, &err) != CPLAT_OK)
    {
        (void)fprintf(stderr, "エラー: 所有者、グループ、権限を引き継げません: %s\n", security_path);
        result = EXIT_CODE_EXEC_FAILURE;
    }

    if (result == EXIT_CODE_OK)
    {
        unsigned int retry = 0U;

        /*
         * Windows では、ほかのプログラムが専用ファイルを開いている間、置き換えが失敗することがある。
         * 初回の試行の後、一定の間隔で再試行する。
         */
        while (cplat_rename(temp_path.data, trace_path, &err) != CPLAT_OK)
        {
            cplat_timespan interval;

            if (retry >= RENAME_RETRY_COUNT)
            {
                (void)fprintf(stderr, "エラー: 専用ファイルを置き換えられません: %s\n", trace_path);
                result = EXIT_CODE_EXEC_FAILURE;
                break;
            }

            retry++;

            if (cplat_timespan_from_seconds(RENAME_RETRY_INTERVAL_SECONDS, &interval) == CPLAT_OK)
            {
                /* 待機の中断は次の試行に影響しないため、戻り値は明示的に破棄する。 */
                (void)cplat_sleep(interval);
            }
        }
    }

    if (result != EXIT_CODE_OK)
    {
        /* 失敗の診断は表示済みのため、一時ファイルの削除の失敗は終了コードに影響させない。戻り値は明示的に破棄する。 */
        (void)cplat_remove(temp_path.data, NULL);
    }

    buffer_dispose(&temp_path);
    return result;
}

/* Doxygen コメントは、宣言に記載 */

static int apply_set(text_buffer *buf, const char *service_key, const key_assignment *assignments, size_t count,
                     const char *nl)
{
    jsonc_object root;
    text_buffer unit = {NULL, 0U, 0U};
    int result = EXIT_CODE_OK;
    size_t i;

    memset(&root, 0, sizeof(root));

    for (i = 0U; i < count && result == EXIT_CODE_OK; i++)
    {
        size_t index = 0U;
        size_t found;
        int ret = scan_root(buf->data, buf->length, &root);

        if (ret != 0)
        {
            (void)fprintf(stderr, (ret == -2) ? "エラー: メモリを確保できませんでした。\n"
                                              : "エラー: 専用ファイルを JSONC として解析できません。\n");
            result = (ret == -2) ? EXIT_CODE_EXEC_FAILURE : EXIT_CODE_INVALID_CONFIG;
            break;
        }

        if (unit.data == NULL && detect_indent_unit(buf->data, &root, &unit) != 0)
        {
            (void)fprintf(stderr, "エラー: メモリを確保できませんでした。\n");
            result = EXIT_CODE_EXEC_FAILURE;
            break;
        }

        found = find_member(buf->data, &root, service_key, &index);

        if (found > 1U)
        {
            (void)fprintf(stderr, "エラー: サービスの項目が重複しています: %s\n", service_key);
            result = EXIT_CODE_INVALID_CONFIG;
        }
        else if (found == 1U)
        {
            int changed = 0;

            if (buf->data[root.members[index].value_start] != '{')
            {
                (void)fprintf(stderr, "エラー: サービスの項目がオブジェクトではありません: %s\n", service_key);
                result = EXIT_CODE_INVALID_CONFIG;
            }
            else
            {
                result = set_service_key(buf, root.members[index].value_start, unit.data, assignments[i].key,
                                         assignments[i].json_value, nl, &changed);
            }
        }
        else
        {
            /* サービスの項目がないため、すべてのキーを持つ項目を最上位の末尾に加える。 */
            text_buffer indent = {NULL, 0U, 0U};
            text_buffer member_text = {NULL, 0U, 0U};
            size_t j;
            int mret = member_indent(buf->data, &root, unit.data, &indent);

            mret |= append_json_string(&member_text, service_key, strlen(service_key));
            mret |= buffer_append_str(&member_text, ": {");

            for (j = 0U; j < count && mret == 0; j++)
            {
                mret |= buffer_append_str(&member_text, (j == 0U) ? "" : ",");
                mret |= buffer_append_str(&member_text, nl);
                mret |= buffer_append_str(&member_text, indent.data);
                mret |= buffer_append_str(&member_text, unit.data);
                mret |= append_json_string(&member_text, assignments[j].key, strlen(assignments[j].key));
                mret |= buffer_append_str(&member_text, ": ");
                mret |= buffer_append_str(&member_text, assignments[j].json_value);
            }

            mret |= buffer_append_str(&member_text, nl);
            mret |= buffer_append_str(&member_text, indent.data);
            mret |= buffer_append_str(&member_text, "}");

            if (mret == 0)
            {
                mret = append_member(buf, &root, indent.data, member_text.data, nl);
            }

            buffer_dispose(&indent);
            buffer_dispose(&member_text);

            if (mret != 0)
            {
                (void)fprintf(stderr, "エラー: メモリを確保できませんでした。\n");
                result = EXIT_CODE_EXEC_FAILURE;
            }

            break;
        }
    }

    buffer_dispose(&unit);
    object_dispose(&root);
    return result;
}

/* Doxygen コメントは、宣言に記載 */

static int apply_clear(text_buffer *buf, const char *service_key, int *changed)
{
    jsonc_object root;
    int result = EXIT_CODE_OK;

    memset(&root, 0, sizeof(root));

    for (;;)
    {
        size_t index = 0U;
        int ret = scan_root(buf->data, buf->length, &root);

        if (ret != 0)
        {
            (void)fprintf(stderr, (ret == -2) ? "エラー: メモリを確保できませんでした。\n"
                                              : "エラー: 専用ファイルを JSONC として解析できません。\n");
            result = (ret == -2) ? EXIT_CODE_EXEC_FAILURE : EXIT_CODE_INVALID_CONFIG;
            break;
        }

        if (service_key == NULL)
        {
            if (root.count == 0U)
            {
                break;
            }

            /* 後ろから 1 件ずつ取り除く。取り除くたびに位置を求め直す。 */
            index = root.count - 1U;
        }
        else if (find_member(buf->data, &root, service_key, &index) == 0U)
        {
            break;
        }

        if (remove_member(buf, &root, index) != 0)
        {
            (void)fprintf(stderr, "エラー: メモリを確保できませんでした。\n");
            result = EXIT_CODE_EXEC_FAILURE;
            break;
        }

        *changed = 1;
    }

    object_dispose(&root);
    return result;
}

/* Doxygen コメントは、宣言に記載 */

static int apply_disable(text_buffer *buf, const char *service_key, const char *nl, int *changed)
{
    jsonc_object root;
    text_buffer unit = {NULL, 0U, 0U};
    int result = EXIT_CODE_OK;
    size_t i = 0U;

    memset(&root, 0, sizeof(root));

    for (;;)
    {
        size_t index = 0U;
        int ret = scan_root(buf->data, buf->length, &root);

        if (ret != 0)
        {
            (void)fprintf(stderr, (ret == -2) ? "エラー: メモリを確保できませんでした。\n"
                                              : "エラー: 専用ファイルを JSONC として解析できません。\n");
            result = (ret == -2) ? EXIT_CODE_EXEC_FAILURE : EXIT_CODE_INVALID_CONFIG;
            break;
        }

        if (unit.data == NULL && detect_indent_unit(buf->data, &root, &unit) != 0)
        {
            (void)fprintf(stderr, "エラー: メモリを確保できませんでした。\n");
            result = EXIT_CODE_EXEC_FAILURE;
            break;
        }

        if (service_key == NULL)
        {
            /* disable はメンバーの数を変えないため、番号で順に処理できる。 */
            if (i >= root.count)
            {
                break;
            }

            index = i;
            i++;
        }
        else
        {
            size_t found = find_member(buf->data, &root, service_key, &index);

            if (found == 0U || i > 0U)
            {
                break;
            }

            if (found > 1U)
            {
                (void)fprintf(stderr, "エラー: サービスの項目が重複しています: %s\n", service_key);
                result = EXIT_CODE_INVALID_CONFIG;
                break;
            }

            i++;
        }

        if (buf->data[root.members[index].value_start] != '{')
        {
            /* 値がオブジェクトでない項目は、無効化できないため飛ばす。 */
            (void)fprintf(stderr, "警告: サービスの項目がオブジェクトではないため、飛ばしました: %.*s\n",
                          (int)(root.members[index].key_end - root.members[index].key_start),
                          buf->data + root.members[index].key_start);
            continue;
        }

        result = set_service_key(buf, root.members[index].value_start, unit.data, "enabled", "false", nl, changed);
        if (result != EXIT_CODE_OK)
        {
            break;
        }
    }

    buffer_dispose(&unit);
    object_dispose(&root);
    return result;
}

/* Doxygen コメントは、宣言に記載 */

static int build_new_file(text_buffer *buf, const char *service_key, const key_assignment *assignments, size_t count)
{
    int ret = 0;
    size_t i;

    ret |= buffer_append_str(buf, "{\n  ");
    ret |= append_json_string(buf, service_key, strlen(service_key));
    ret |= buffer_append_str(buf, ": {");

    for (i = 0U; i < count; i++)
    {
        ret |= buffer_append_str(buf, (i == 0U) ? "\n    " : ",\n    ");
        ret |= append_json_string(buf, assignments[i].key, strlen(assignments[i].key));
        ret |= buffer_append_str(buf, ": ");
        ret |= buffer_append_str(buf, assignments[i].json_value);
    }

    ret |= buffer_append_str(buf, "\n  }\n}\n");
    return (ret == 0) ? 0 : -1;
}
