#include <testfw.h>

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <type_traits>
#include <vector>

#include <cplat/base/platform.h>
#include <porter/porter_spec.h>

// libporter が公開エクスポートすべき関数の一覧。
// 関数の追加・削除は、このテーブルのみを編集する。
// 名前一致チェックとシグネチャの static_assert は、いずれも本テーブルから生成する。
#define POTR_EXPORT_FUNCTION_TABLE(EXPORT_ENTRY) \
    EXPORT_ENTRY(potr_service_open, \
                 int(POTR_API *)(const potr_global_config *global, const potr_service_def *service, potr_role role, \
                                 uint32_t member_id, const char *const *bind_addrs, size_t bind_addr_count, \
                                 const potr_block_entry *blocks, size_t block_count, potr_recv_fn callback, \
                                 potr_context **handle, const char *trace_config_path)) \
    EXPORT_ENTRY(potr_service_open_from_config, \
                 int(POTR_API *)(const char *config_path, int64_t service_id, potr_role role, uint32_t member_id, \
                                 const char *const *bind_addrs, size_t bind_addr_count, \
                                 const potr_block_entry *blocks, size_t block_count, potr_recv_fn callback, \
                                 potr_context **handle)) \
    EXPORT_ENTRY(potr_service_send, int(POTR_API *)(potr_context * handle, potr_peer_id peer_id, const void *data, \
                                                    size_t size, int flags, potr_send_results *results)) \
    EXPORT_ENTRY(potr_peer_disconnect, int(POTR_API *)(potr_context * handle, potr_peer_id peer_id)) \
    EXPORT_ENTRY(potr_service_renew_group_key, int(POTR_API *)(potr_context * handle)) \
    EXPORT_ENTRY(potr_service_block, \
                 int(POTR_API *)(potr_context * handle, const potr_block_peer *peer, size_t path_index)) \
    EXPORT_ENTRY(potr_service_unblock, \
                 int(POTR_API *)(potr_context * handle, const potr_block_peer *peer, size_t path_index)) \
    EXPORT_ENTRY(potr_service_get_blocks, int(POTR_API *)(potr_context * handle, potr_block_info * items, \
                                                          size_t capacity, size_t *total)) \
    EXPORT_ENTRY(potr_peer_connect, int(POTR_API *)(potr_context * handle, const potr_block_peer *peer)) \
    EXPORT_ENTRY(potr_service_close, int(POTR_API *)(potr_context * handle)) \
    EXPORT_ENTRY(potr_tracer_get, cplat_tracer *(POTR_API *)(void)) \
    EXPORT_ENTRY(potr_service_get_type, int(POTR_API *)(const char *config_path, int64_t service_id, potr_type *type)) \
    EXPORT_ENTRY( \
        potr_config_validate_file, \
        int(POTR_API *)(const char *config_path, const potr_config_validate_options *options, size_t *issue_count)) \
    EXPORT_ENTRY(potr_config_list_service_ids, int(POTR_API *)(const char *config_path, int64_t **ids, size_t *count)) \
    EXPORT_ENTRY(potr_config_service_ids_free, void(POTR_API *)(int64_t *ids)) \
    EXPORT_ENTRY(potr_trace_config_path_derive, \
                 int(POTR_API *)(const char *base_config_path, char **trace_config_path)) \
    EXPORT_ENTRY(potr_trace_config_path_free, void(POTR_API *)(char *trace_config_path)) \
    EXPORT_ENTRY(potr_trace_config_validate_file, \
                 int(POTR_API *)(const char *trace_config_path, const potr_config_validate_options *options, \
                                 size_t *issue_count)) \
    EXPORT_ENTRY(potr_member_id_resolve, int(POTR_API *)(const potr_service_def *service, uint32_t *member_id_out)) \
    EXPORT_ENTRY(potr_member_id_resolve_from_config, \
                 int(POTR_API *)(const char *config_path, int64_t service_id, uint32_t *member_id_out)) \
    EXPORT_ENTRY(potr_peer_find_by_member, \
                 int(POTR_API *)(potr_context * handle, uint32_t member_id, potr_peer_id *peer_id_out)) \
    EXPORT_ENTRY(potr_peer_find_by_address, \
                 int(POTR_API *)(potr_context * handle, const char *address, potr_peer_id *peer_id_out)) \
    EXPORT_ENTRY(potr_peer_get_info, \
                 int(POTR_API *)(potr_context * handle, potr_peer_id peer_id, potr_peer_info *info_out))

// libporter が公開エクスポートすべき変数の一覧。
// 現時点ではエントリなし (公開ヘッダーに dllexport 付きの変数エクスポートが存在しないため)。
// 公開ヘッダーへ変数エクスポートを追加する場合は、ここへ X(変数名, 型 *) の形で登録する。
#define POTR_EXPORT_VARIABLE_TABLE(EXPORT_ENTRY)

#define POTR_EXPORT_TABLE(EXPORT_ENTRY) \
    POTR_EXPORT_FUNCTION_TABLE(EXPORT_ENTRY) \
    POTR_EXPORT_VARIABLE_TABLE(EXPORT_ENTRY)

// テーブルからシグネチャの static_assert と期待シンボル名一覧を生成する。
POTR_EXPORT_TABLE(TESTFW_EXPORT_STATIC_ASSERT_ENTRY)

static const char *const kExpectedExportNames[] = {POTR_EXPORT_TABLE(TESTFW_EXPORT_NAME_ENTRY)};

static const std::map<std::string, std::string> kExpectedExportSignatures = {
    POTR_EXPORT_TABLE(TESTFW_EXPORT_SIGNATURE_ENTRY)};

class exportTest : public Test
{
  protected:
    std::string workspace_root;
    std::string dll_path;

    // [サブ手順 名前=exportTest.SetUp]
    void SetUp() override
    {
        workspace_root = findWorkspaceRoot();
        // [状態確認] - workspace_root.empty() の戻り値が false であること。
        ASSERT_FALSE(workspace_root.empty()) << "ワークスペースルートが見つかりません";
        dll_path = workspace_root + "/app/porter/prod/lib/libporter" TESTFW_SHARED_LIBRARY_EXTENSION;
    }
    // [サブ手順終了]
};

// libporter のエクスポート シンボル名に不足や想定外がないことの確認
// [サブ手順参照 名前=exportTest.SetUp]
TEST_F(exportTest, symbol_names_match)
{
    // Arrange
    // [状態] - POTR_EXPORT_TABLE から期待シンボル名一覧を構築する。
    std::set<std::string> expected(std::begin(kExpectedExportNames), std::end(kExpectedExportNames));
#if defined(PLATFORM_WINDOWS)
    // _ident_manifest_libporter_dll は gen_ident_manifest.py が自動生成するビルド識別データであり、
    // 関数ではないためシグネチャ検証の対象外としつつ、名前一致の期待値には含める。
    // [状態] - IDENT manifest シンボル名を期待値へ追加する (Windows のみ実際にエクスポートされる)。
    expected.insert(testing::identManifestSymbolName("libporter" TESTFW_SHARED_LIBRARY_EXTENSION));
#endif /* PLATFORM_WINDOWS */

    // Pre-Assert

    // Act
    // [手順] - libporter の共有ライブラリのパスを指定して testing::getActualExportNames() を呼び出す。
    std::set<std::string> actual = testing::getActualExportNames(dll_path);

    // Assert
    // [サブ手順参照 名前=testing.expectExportNamesMatch]
    testing::expectExportNamesMatch(
        expected, actual,
        kExpectedExportSignatures); // 期待シンボルとの不足や想定外がないこと (Windows / Linux とも完全一致)。
}

// 公開ヘッダーの変数宣言が dllexport マクロ (POTR_EXPORT) を
// 伴わずに追加されていないことの確認
// [サブ手順参照 名前=exportTest.SetUp]
TEST_F(exportTest, public_header_variables_declare_export_macro)
{
    // Arrange
    // [状態] - 公開ヘッダーのディレクトリを "/app/porter/prod/include" に設定する。
    std::string include_dir = workspace_root + "/app/porter/prod/include";

    // Pre-Assert

    // Act
    // [手順] - 公開ヘッダーのディレクトリと POTR_EXPORT を指定して testing::findUndecoratedExternVariables() を呼び出す。
    std::vector<std::string> undecorated = testing::findUndecoratedExternVariables(include_dir, "POTR_EXPORT");

    // Assert
    // [確認_正常系] - undecorated.empty() の戻り値が true であること。
    EXPECT_TRUE(undecorated.empty()) << "POTR_EXPORT を伴わない変数宣言: " << testing::joinNames(undecorated);
}
