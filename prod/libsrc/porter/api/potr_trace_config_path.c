/**
 *******************************************************************************
 *  @file           potr_trace_config_path.c
 *  @brief          トレース設定ファイルのパス導出と解放の公開 API を実装します。
 *******************************************************************************
 */

#include <cplat/crt/stdlib.h>

#include <porter/porter_result.h>
#include <porter/porter_spec.h>
#include <porter/protocol/config_trace.h>

/* Doxygen コメントは、宣言に記載 */

int POTR_API potr_trace_config_path_derive(const char *config_path, char **trace_path_out)
{
    /* 引数の誤りを含め、失敗時は出力を NULL にする。 */
    if (trace_path_out != NULL)
    {
        *trace_path_out = NULL;
    }

    return potr_internal_trace_config_derive_path(config_path, trace_path_out);
}

/* Doxygen コメントは、宣言に記載 */

void POTR_API potr_trace_config_path_free(char *trace_path)
{
    cplat_free(trace_path);
}
