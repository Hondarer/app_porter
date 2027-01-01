#ifndef MOCK_PORTER_H
#define MOCK_PORTER_H

#include <cplat/base/platform.h>
#include <testfw.h>
#include <porter.h>
#include <porter/potr_block.h>
#include <porter/potr_context.h>
#include <cplat/trace/tracer.h>
extern "C"
{
#include <porter/potr_delivery.h>
#include <porter/potr_path_event.h>
#include <porter/potr_peer_table.h>
#include <porter/infra/potr_result.h>
#include <porter/infra/potr_send_limiter.h>
#include <porter/infra/potr_send_queue.h>
#include <porter/infra/potr_socket_io.h>
#include <porter/infra/potr_tcp_control.h>
#include <porter/protocol/packet.h>
#include <porter/protocol/packet_seal.h>
#include <porter/protocol/payload_limit.h>
#include <porter/protocol/window.h>
#include <porter/security/certificate.h>
#include <porter/security/group_key_renewal.h>
#include <porter/security/potr_auth.h>
#include <porter/thread/potr_block_apply.h>
#include <porter/thread/potr_connected_threads.h>
#include <porter/thread/potr_connect_thread.h>
#include <porter/thread/potr_health_thread.h>
#include <porter/thread/potr_recv_thread.h>
#include <porter/thread/potr_send_thread.h>
#include <porter/trace/trace_point.h>
#include <porter/trace/trace_recorder.h>
#include "../../prod/libsrc/porter/api/api_close_udp.h"
#include "../../prod/libsrc/porter/api/api_context_cleanup.h"
#include "../../prod/libsrc/porter/api/api_open_internal.h"
#include "../../prod/libsrc/porter/api/api_open_paths.h"
#include "../../prod/libsrc/porter/api/api_open_paths_common.h"
#include "../../prod/libsrc/porter/api/api_open_paths_udp.h"
#include "../../prod/libsrc/porter/api/api_open_paths_tcp.h"

#include "../../prod/libsrc/porter/thread/thread_recv_block.h"
#include "../../prod/libsrc/porter/thread/thread_recv_dispatch.h"
#include "../../prod/libsrc/porter/thread/thread_recv_fin.h"
#include "../../prod/libsrc/porter/thread/thread_recv_session.h"
#include "../../prod/libsrc/porter/thread/thread_recv_slot.h"
#include "../../prod/libsrc/porter/thread/thread_recv_validate.h"
#include "../../prod/libsrc/porter/thread/thread_connect_prepare.h"
#include "../../prod/libsrc/porter/thread/thread_recv_window.h"
#include "../../prod/libsrc/porter/thread/thread_recv_health.h"
#include "../../prod/libsrc/porter/thread/thread_recv_report.h"
}

#if defined(COMPILER_MSVC)
    #pragma comment(linker, "/INCLUDE:_mock_impl_thread_recv_session_discard_fragments")
    #pragma comment(linker, "/INCLUDE:_mock_impl_thread_recv_session_note_lost_data")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_receive_start_mark_lost")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_flow_control_query_is_addressed")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_flow_control_query_capacity")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_flow_control_send_receiver_query")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_flow_control_on_receive_start")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_flow_control_on_window_size")
    #pragma comment(linker, "/INCLUDE:_mock_impl_thread_recv_session_advance_receive")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_receiver_is_silent")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_receiver_record_reject")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_receiver_requester_state")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_receiver_get_close_status")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_receiver_unconfirmed_list")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_receiver_query_list")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_window_send_resend_record")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_window_send_record_resend")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_packet_build_flow_control_query")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_receive_start_fin_seq")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_receive_start_advance")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_receive_start_adopt")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_report_undelivered")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_mark_undelivered")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_delivery_notify")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_delivery_accept_limit")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_delivery_accept_fin")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_delivery_accept_shared")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_delivery_accept_single")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_receive_notice_from_packet")
    #pragma comment(linker, "/INCLUDE:_mock_impl_api_decide_udp_close_result")
    #pragma comment(linker, "/INCLUDE:_mock_impl_api_confirm_udp_delivery")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_certificate_connect")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_trace_recorder_create")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_trace_recorder_get_capture")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_trace_recorder_record")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_trace_recorder_is_suppressing")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_trace_recorder_is_recording")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_trace_recorder_poll")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_trace_recorder_take_request_resource")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_trace_recorder_begin_close")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_trace_recorder_close")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_trace_point_record_send")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_trace_point_record_recv")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_certificate_key")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_certificate_key_for_peer")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_packet_seal_for_group_peer")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_send_queue_push_wait_epoch")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_send_queue_push_epoch")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_peer_create_group_fixed")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_peer_create_group_range")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_peer_ensure_recv_state")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_peer_rebase_recv_window")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_peer_release_recv_state")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_recv_release_held")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_recv_report_oversized")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_peer_find_group_fixed")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_peer_find_group_by_session")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_peer_find_group_range_by_learned_addr")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_group_check_released_session")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_group_record_released_session")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_group_mark_fixed_released")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_group_send_fin_to_peer")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_group_released_deadline")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_auth_session_set_expected_peer_name")
    #pragma comment(linker, "/INCLUDE:_mock_impl_api_open_paths_unicast_raw_group")
    #pragma comment(linker, "/INCLUDE:_mock_impl_api_group_retry_unbound_paths")
    #pragma comment(linker, "/INCLUDE:_mock_impl_thread_recv_update_path_health")
    #pragma comment(linker, "/INCLUDE:_mock_impl_thread_recv_window_accept_outer")
    #pragma comment(linker, "/INCLUDE:_mock_impl_thread_recv_window_scan_ping_gap")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_certificate_note_group_key")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_certificate_take_group_key_stop")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_group_key_renewal_start")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_group_key_renewal_stop")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_group_key_renewal_request")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_auth_revocations_load")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_auth_revocations_dispose")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_auth_credentials_apply_revocations")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_auth_credentials_get_revocation_state")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_auth_session_reverify")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_block_init")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_block_dispose")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_block_resolve")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_block_add")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_block_remove")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_block_list")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_block_service_paths")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_block_is_service_blocked")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_block_add_pending")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_block_take_pending")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_block_peer_paths")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_block_is_peer_blocked")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_block_station_paths")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_block_rejects_packet")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_block_learn")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_block_is_destination_blocked")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_block_apply_initial")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_block_apply_add")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_block_apply_remove")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_block_apply_peer")
    #pragma comment(linker, "/INCLUDE:_mock_impl_thread_recv_block_apply")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_group_key_renewal_dispose")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_group_key_renewal_wake")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_group_key_renewal_add_receiver_locked")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_group_key_renewal_acknowledge_locked")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_group_key_renewal_restart_receiver_locked")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_group_key_renewal_resend_interval")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_group_send_block_fin")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_group_release_blocked_peer")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_group_find_blocked_release")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_send_queue_discard")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_send_queue_discard_peer")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_send_queue_is_current")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_send_queue_end_connection")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_send_queue_discard_reason")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_send_queue_inspect_inflight")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_send_queue_drop_epoch")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_udp_sendto_block_fin")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_udp_sendto_fin")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_tcp_send_block_fin_locked")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_window_send_discard")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_certificate_group_connect")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_certificate_group_forget")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_certificate_send_group_key_locked")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_peer_send_ping")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_certificate_tick")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_certificate_receive")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_certificate_dispose")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_certificate_state_dispose")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_certificate_initialize")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_path_group_select")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_payload_limit_from_packet")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_payload_limit_observe")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_receiver_accept")
    #pragma comment(linker, "/INCLUDE:_mock_impl_thread_recv_report_tick")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_peer_find_by_id")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_peer_send_fin")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_peer_free")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_trace_get")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_tracer_get")
    #pragma comment(linker, "/INCLUDE:_mock_impl_api_context_dispose_resources")
    #pragma comment(linker, "/INCLUDE:_mock_impl_api_context_dispose_tcp_sync")
    #pragma comment(linker, "/INCLUDE:_mock_impl_api_open_paths_by_type")
    #pragma comment(linker, "/INCLUDE:_mock_impl_api_service_open_validated")
    #pragma comment(linker, "/INCLUDE:_mock_impl_api_setup_dest_addr")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_callback_emit")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_callback_mutex_dispose")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_callback_mutex_init")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_comm_recv_thread_start")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_comm_recv_thread_stop")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_connect_thread_start")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_connect_thread_stop")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_copy_tcp_path_states")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_emit_service_path_events_locked")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_in_own_callback")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_health_thread_start")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_health_thread_stop")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_health_thread_wake")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_packet_build_fin")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_packet_build_packed")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_packet_build_ping")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_packet_parse")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_packet_unpack_next")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_packet_wire_size")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_peer_create")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_peer_find_by_session")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_peer_path_clear")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_peer_table_dispose")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_peer_table_init")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_peer_table_send_fin")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_result_from_error")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_result_from_socket_result")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_send_queue_abort")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_send_queue_complete")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_send_queue_complete_failed")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_send_queue_dispose")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_send_queue_has_unsent")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_send_queue_count_unsent")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_send_queue_init")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_send_queue_peek")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_send_queue_peek_timed")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_send_queue_pop")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_send_queue_shutdown")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_send_queue_try_pop")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_send_queue_wait_drained")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_send_queue_wait_drained_until")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_close_deadline_publish")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_close_remaining")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_close_is_expired")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_health_send_data_record")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_tcp_conn_request_close")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_tcp_conn_request_close_all")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_tcp_connect_prep_stop")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_tcp_conn_release")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_tcp_conn_set_drain_all")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_tcp_conn_drain")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_udp_sendto")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_udp_sendto_multi")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_tcp_send_all_locked")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_send_limiter_init")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_send_limiter_dispose")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_send_limiter_check")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_send_limiter_consume")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_tcp_send_all")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_tcp_check_writable")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_count_sent_size")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_tcp_frame_reader_reset")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_tcp_frame_reader_step")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_send_queue_waiter_begin")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_send_queue_waiter_wait")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_send_queue_waiter_wait_deferred")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_send_queue_waiter_end")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_send_queue_lock_push")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_send_queue_unlock_push")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_send_thread_start")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_send_thread_stop")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_start_connected_threads")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_sync_service_path_state_locked")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_tcp_health_thread_start")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_tcp_health_thread_stop")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_tcp_health_thread_wake")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_tcp_health_thread_wake_all")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_tcp_recv_thread_start")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_tcp_recv_thread_stop")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_tcp_send_control_packet")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_tcp_send_ping_now")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_tcp_announce_ping_state_locked")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_window_dispose")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_window_init")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_window_send_init")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_window_recv_pop")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_window_recv_reset")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_window_recv_push")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_window_send_get")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_window_send_mark_resend")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_window_send_is_resend_marked")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_window_send_first_resend")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_window_send_clear_resend")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_window_send_clear_all_resends")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_window_send_push")
    #pragma comment(linker, "/INCLUDE:_mock_impl_thread_recv_apply_remote_path_ping_state")
    #pragma comment(linker, "/INCLUDE:_mock_impl_thread_recv_authenticate_packet")
    #pragma comment(linker, "/INCLUDE:_mock_impl_thread_recv_replay_packet")
    #pragma comment(linker, "/INCLUDE:_mock_impl_thread_recv_check_src_addr")
    #pragma comment(linker, "/INCLUDE:_mock_impl_thread_recv_disconnect_peer_all_paths")
    #pragma comment(linker, "/INCLUDE:_mock_impl_thread_recv_disconnect_service_all_paths")
    #pragma comment(linker, "/INCLUDE:_mock_impl_thread_recv_dispatch_packet")
    #pragma comment(linker, "/INCLUDE:_mock_impl_thread_recv_fin_fire")
    #pragma comment(linker, "/INCLUDE:_mock_impl_thread_recv_fin_on_ack")
    #pragma comment(linker, "/INCLUDE:_mock_impl_thread_recv_fin_on_packet")
    #pragma comment(linker, "/INCLUDE:_mock_impl_thread_recv_fin_pending_reached")
    #pragma comment(linker, "/INCLUDE:_mock_impl_thread_recv_session_adopt")
    #pragma comment(linker, "/INCLUDE:_mock_impl_thread_recv_set_all_path_ping_states")
    #pragma comment(linker, "/INCLUDE:_mock_impl_thread_recv_set_path_ping_state")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_flow_control_resolve")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_flow_control_start")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_flow_control_stop")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_flow_control_trace_resource_ops")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_flow_control_sync_trace_resource")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_flow_control_sync_trace")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_flow_control_admit")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_flow_control_release")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_flow_control_on_received")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_flow_control_on_payload_limit")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_flow_control_tick")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_flow_control_on_peer_freed")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_flow_control_refused")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_flow_control_on_packet")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_flow_control_send_query")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_flow_control_on_peer_packet")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_flow_control_piggyback_limit")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_flow_control_piggyback_complete")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_flow_control_suppressed")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_flow_control_peer_state")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_flow_control_peer_mark_blocking")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_flow_control_note_queue_full")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_flow_control_collect_slow_peers_locked")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_flow_control_slow_peer_record_locked")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_flow_control_slow_peer_rejected_locked")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_packet_build_flow_control")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_flow_control_report_limit")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_send_queue_check_space")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_send_queue_wait_flow")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_send_queue_wake_flow")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_send_queue_request_resend")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_send_queue_take_resend")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_send_queue_finish_resend")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_send_queue_get_failure")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_send_queue_measure_packet")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_send_queue_defer")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_send_queue_complete_deferred")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_receiver_flow_suppressed")
    #pragma comment(linker, "/INCLUDE:_mock_impl_thread_recv_slot_deliver_payload_elem")
    #pragma comment(linker, "/INCLUDE:_mock_impl_thread_recv_slot_init_ctx")
    #pragma comment(linker, "/INCLUDE:_mock_impl_thread_recv_slot_init_peer")
    #pragma comment(linker, "/INCLUDE:_mock_impl_thread_recv_sync_path_state")
    #pragma comment(linker, "/INCLUDE:_mock_impl_thread_recv_wake_udp_interrupt_ping")
    #pragma comment(linker, "/INCLUDE:_mock_impl_thread_recv_window_check_reorder_timeout")
    #pragma comment(linker, "/INCLUDE:_mock_impl_thread_recv_window_check_resend_timeout")
    #pragma comment(linker, "/INCLUDE:_mock_impl_thread_recv_window_release_held")
    #pragma comment(linker, "/INCLUDE:_mock_impl_thread_recv_window_on_nack")
    #pragma comment(linker, "/INCLUDE:_mock_impl_thread_recv_window_wait_fin_target")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_trace_socket_failure_at")
    #pragma comment(linker, "/INCLUDE:_mock_impl_api_open_paths_unicast")
    #pragma comment(linker, "/INCLUDE:_mock_impl_api_open_paths_multicast")
    #pragma comment(linker, "/INCLUDE:_mock_impl_api_open_paths_broadcast")
    #pragma comment(linker, "/INCLUDE:_mock_impl_api_open_paths_unicast_bidir")
    #pragma comment(linker, "/INCLUDE:_mock_impl_api_open_paths_unicast_bidir_n1")
    #pragma comment(linker, "/INCLUDE:_mock_impl_api_open_paths_tcp")
    #pragma comment(linker, "/INCLUDE:_mock_impl_api_paths_resolve_ipv4")
    #pragma comment(linker, "/INCLUDE:_mock_impl_api_paths_parse_ipv4")
    #pragma comment(linker, "/INCLUDE:_mock_impl_thread_connect_read_first_packet")
    #pragma comment(linker, "/INCLUDE:_mock_impl_thread_connect_session_compare")
    #pragma comment(linker, "/INCLUDE:_mock_impl_thread_connect_with_timeout")
    #pragma comment(linker, "/INCLUDE:_mock_impl_thread_connect_peer_allowed")
    #pragma comment(linker, "/INCLUDE:_mock_impl_thread_recv_health_check_peers")
    #pragma comment(linker, "/INCLUDE:_mock_impl_thread_recv_health_check_slow_peers")
    #pragma comment(linker, "/INCLUDE:_mock_impl_thread_recv_health_check_service")
    #pragma comment(linker, "/INCLUDE:_mock_impl_thread_recv_health_wake_tcp")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_auth_credentials_create")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_auth_credentials_dispose")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_auth_credentials_measure_certificate_list")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_auth_session_create")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_auth_session_dispose")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_auth_session_receive")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_auth_session_take_output")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_auth_session_get_timeout")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_auth_session_handle_timeout")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_auth_session_export_keys")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_internal_auth_session_failure_reason")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_service_open_from_config")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_service_get_type")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_service_send")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_service_close")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_member_id_resolve_from_config")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_peer_find_by_member")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_peer_get_info")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_peer_connect")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_service_block")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_service_unblock")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_service_get_blocks")
    #pragma comment(linker, "/INCLUDE:_mock_impl_potr_service_renew_group_key")
#endif /* COMPILER_MSVC */

/** 実関数へ委譲する公開関数を解決する porter の共有ライブラリ名。 */
inline constexpr char kLibPorterName[] = "libporter" TESTFW_SHARED_LIBRARY_EXTENSION;

extern int delegate_real_potr_service_open_from_config(const char *config_path, int64_t service_id, potr_role role,
                                                       uint32_t member_id, const char *const *bind_addrs,
                                                       size_t bind_addr_count, const potr_block_entry *blocks,
                                                       size_t block_count, potr_recv_fn callback,
                                                       potr_context **handle);
extern int delegate_real_potr_service_get_type(const char *config_path, int64_t service_id, potr_type *type);
extern int delegate_real_potr_service_send(potr_context *handle, potr_peer_id peer_id, const void *data, size_t size,
                                           int flags, potr_send_results *results);
extern int delegate_real_potr_service_close(potr_context *handle);
extern int delegate_real_potr_member_id_resolve_from_config(const char *config_path, int64_t service_id,
                                                            uint32_t *member_id_out);
extern int delegate_real_potr_peer_find_by_member(potr_context *handle, uint32_t member_id, potr_peer_id *peer_id_out);
extern int delegate_real_potr_peer_get_info(potr_context *handle, potr_peer_id peer_id, potr_peer_info *info_out);
extern int delegate_real_potr_peer_connect(potr_context *handle, const potr_block_peer *peer);
extern int delegate_real_potr_service_block(potr_context *handle, const potr_block_peer *peer, size_t path_index);
extern int delegate_real_potr_service_unblock(potr_context *handle, const potr_block_peer *peer, size_t path_index);
extern int delegate_real_potr_service_get_blocks(potr_context *handle, potr_block_info *items, size_t capacity,
                                                 size_t *total);
extern int delegate_real_potr_service_renew_group_key(potr_context *handle);

class Mock_porter
{
  public:
    // Peer table mock methods
    MOCK_METHOD(potr_internal_peer_context *, potr_internal_peer_find_by_id, (const potr_context *, potr_peer_id));
    MOCK_METHOD(void, potr_internal_peer_send_fin, (potr_context *, potr_internal_peer_context *));
    MOCK_METHOD(void, potr_internal_peer_free, (potr_context *, potr_internal_peer_context *));

    // Trace mock methods
    MOCK_METHOD(cplat_tracer *, potr_internal_trace_get, ());
    MOCK_METHOD(cplat_tracer *, potr_tracer_get, ());

    MOCK_METHOD(void, api_context_dispose_resources, (potr_context * ctx));
    MOCK_METHOD(void, api_context_dispose_tcp_sync, (potr_context * ctx));
    MOCK_METHOD(int, api_open_paths_by_type, (potr_context * ctx, potr_role role));
    MOCK_METHOD(int, api_service_open_validated,
                (const potr_global_config *global, const potr_service_def *service, potr_role role, uint32_t member_id,
                 const char *const *bind_addrs, size_t bind_addr_count, const potr_block_entry *blocks,
                 size_t block_count, potr_recv_fn callback, potr_context **handle, const char *trace_config_path));
    MOCK_METHOD(int, api_setup_dest_addr, (potr_context * ctx, potr_role role));
    MOCK_METHOD(void, potr_internal_callback_emit,
                (potr_context * ctx, potr_peer_id peer_id, potr_event event, const void *data, size_t size));
    MOCK_METHOD(void, potr_internal_callback_mutex_dispose, (potr_context * ctx));
    MOCK_METHOD(int, potr_internal_callback_mutex_init, (potr_context * ctx));
    MOCK_METHOD(int, potr_internal_comm_recv_thread_start, (potr_context * ctx));
    MOCK_METHOD(void, potr_internal_comm_recv_thread_stop, (potr_context * ctx));
    MOCK_METHOD(int, potr_internal_connect_thread_start, (potr_context * ctx));
    MOCK_METHOD(void, potr_internal_connect_thread_stop, (potr_context * ctx));
    MOCK_METHOD(void, potr_internal_copy_tcp_path_states, (const potr_context *ctx, int *states));
    MOCK_METHOD(void, potr_internal_emit_service_path_events_locked,
                (potr_context * ctx, const potr_internal_prepared_path_events *prepared));
    MOCK_METHOD(int, potr_internal_in_own_callback, (const potr_context *ctx));
    MOCK_METHOD(int, potr_internal_health_thread_start, (potr_context * ctx));
    MOCK_METHOD(void, potr_internal_health_thread_stop, (potr_context * ctx));
    MOCK_METHOD(void, potr_internal_health_thread_wake, (potr_context * ctx));
    MOCK_METHOD(int, potr_internal_packet_build_fin,
                (potr_packet * packet, const potr_internal_packet_session_hdr *shdr, uint32_t received_next));
    MOCK_METHOD(int, potr_internal_packet_build_packed,
                (potr_packet * out, const potr_internal_packet_session_hdr *shdr, uint32_t seq_num,
                 const void *packed_payload, size_t payload_size, uint32_t window_size));
    MOCK_METHOD(int, potr_internal_packet_build_ping,
                (potr_packet * packet, const potr_internal_packet_session_hdr *shdr, uint32_t seq_num,
                 uint32_t window_size, const uint8_t *health_payload, uint16_t health_payload_size));
    MOCK_METHOD(int, potr_internal_packet_parse, (potr_packet * packet, const void *buf, size_t buf_size));
    MOCK_METHOD(int, potr_internal_packet_unpack_next,
                (const potr_packet *container, size_t *offset, potr_packet *elem_out));
    MOCK_METHOD(size_t, potr_internal_packet_wire_size, (const potr_packet *packet));
    MOCK_METHOD(potr_internal_peer_context *, potr_internal_peer_create,
                (potr_context * ctx, const cplat_ipv4_endpoint *sender_addr, int path_idx));
    MOCK_METHOD(potr_internal_peer_context *, potr_internal_peer_find_by_session,
                (const potr_context *ctx, uint32_t session_id, const cplat_utc_time *session_ts));
    MOCK_METHOD(void, potr_internal_peer_path_clear,
                (const potr_context *ctx, potr_internal_peer_context *peer, int path_idx));
    MOCK_METHOD(void, potr_internal_peer_table_dispose, (potr_context * ctx));
    MOCK_METHOD(int, potr_internal_peer_table_init, (potr_context * ctx));
    MOCK_METHOD(void, potr_internal_peer_table_send_fin, (potr_context * ctx));
    MOCK_METHOD(int, potr_internal_result_from_error, (const cplat_error *detail));
    MOCK_METHOD(int, potr_internal_result_from_socket_result, (int cplat_result, const cplat_error *detail));
    MOCK_METHOD(void, potr_internal_send_queue_abort, (potr_internal_send_queue * q, int error));
    MOCK_METHOD(void, potr_internal_send_queue_complete, (potr_internal_send_queue * q));
    MOCK_METHOD(void, potr_internal_send_queue_complete_failed, (potr_internal_send_queue * q, int error));
    MOCK_METHOD(void, potr_internal_send_queue_dispose, (potr_internal_send_queue * q));
    MOCK_METHOD(int, potr_internal_send_queue_has_unsent, (potr_internal_send_queue * q));
    MOCK_METHOD(size_t, potr_internal_send_queue_count_unsent, (potr_internal_send_queue * q));
    MOCK_METHOD(int, potr_internal_send_queue_init, (potr_internal_send_queue * q, size_t depth, uint16_t max_payload));
    MOCK_METHOD(int, potr_internal_send_queue_peek,
                (potr_internal_send_queue * q, potr_internal_payload_elem *item_out));
    MOCK_METHOD(int, potr_internal_send_queue_peek_timed,
                (potr_internal_send_queue * q, potr_internal_payload_elem *item_out, cplat_timespan timeout));
    MOCK_METHOD(int, potr_internal_send_queue_pop,
                (potr_internal_send_queue * q, potr_internal_payload_elem *item_out, cplat_atomic_i32 *running));
    MOCK_METHOD(void, potr_internal_send_queue_shutdown, (potr_internal_send_queue * q));
    MOCK_METHOD(int, potr_internal_send_queue_try_pop,
                (potr_internal_send_queue * q, potr_internal_payload_elem *item_out));
    MOCK_METHOD(void, potr_internal_send_queue_wait_drained, (potr_internal_send_queue * q));
    MOCK_METHOD(int, potr_internal_send_queue_wait_drained_until,
                (potr_internal_send_queue * q, cplat_monotonic_time deadline));
    MOCK_METHOD(void, potr_internal_close_deadline_publish, (potr_context * ctx));
    MOCK_METHOD(int, potr_internal_close_remaining,
                (potr_context * ctx, int *has_deadline_out, cplat_timespan *remaining_out));
    MOCK_METHOD(int, potr_internal_close_is_expired, (const potr_context *ctx));
    MOCK_METHOD(void, potr_internal_health_send_data_record,
                (potr_context * ctx, int path_idx, cplat_monotonic_time sent_at));
    MOCK_METHOD(void, potr_internal_tcp_conn_request_close, (potr_context * ctx, int path_idx, uint64_t generation));
    MOCK_METHOD(void, potr_internal_tcp_conn_request_close_all, (potr_context * ctx));
    MOCK_METHOD(void, potr_internal_tcp_connect_prep_stop, (potr_context * ctx));
    MOCK_METHOD(void, potr_internal_tcp_conn_release, (potr_context * ctx, int path_idx, uint64_t generation));
    MOCK_METHOD(void, potr_internal_tcp_conn_set_drain_all, (potr_context * ctx, int enabled));
    MOCK_METHOD(void, potr_internal_tcp_conn_drain, (potr_context * ctx, int path_idx));
    MOCK_METHOD(int, potr_internal_udp_sendto,
                (potr_context * ctx, int path_idx, const void *buf, size_t size, const cplat_ipv4_endpoint *endpoint,
                 cplat_error *detail_out));
    MOCK_METHOD(int, potr_internal_udp_sendto_multi,
                (potr_context * ctx, int path_idx, const cplat_socket_datagram *datagrams, size_t count,
                 int *results_out));
    MOCK_METHOD(int, potr_internal_tcp_send_all_locked,
                (potr_context * ctx, int path_idx, const void *buf, size_t size, size_t *sent_out,
                 cplat_error *detail_out));
    MOCK_METHOD(int, potr_internal_send_limiter_init,
                (potr_internal_send_limiter * limiter, uint64_t rate, uint32_t burst_size));
    MOCK_METHOD(void, potr_internal_send_limiter_dispose, (potr_internal_send_limiter * limiter));
    MOCK_METHOD(int, potr_internal_send_limiter_check,
                (potr_internal_send_limiter * limiter, size_t size, size_t *available_out, cplat_timespan *wait_out));
    MOCK_METHOD(int, potr_internal_send_limiter_consume, (potr_internal_send_limiter * limiter, size_t size));
    MOCK_METHOD(int, potr_internal_tcp_send_all,
                (potr_context * ctx, int path_idx, const void *buf, size_t size, size_t *sent_out,
                 cplat_error *detail_out));
    MOCK_METHOD(int, potr_internal_tcp_check_writable, (potr_context * ctx, int path_idx));
    MOCK_METHOD(void, potr_internal_count_sent_size, (potr_context * ctx, size_t size));
    MOCK_METHOD(void, potr_internal_tcp_frame_reader_reset, (potr_internal_tcp_frame_reader * reader));
    MOCK_METHOD(int, potr_internal_tcp_frame_reader_step,
                (potr_internal_tcp_frame_reader * reader, cplat_socket fd, uint8_t *buf, size_t max_buf,
                 int *complete_out, cplat_error *detail_out));
    MOCK_METHOD(void, potr_internal_send_queue_waiter_begin,
                (potr_internal_send_queue * q, potr_internal_send_waiter *waiter, size_t entries));
    MOCK_METHOD(void, potr_internal_send_queue_waiter_wait,
                (potr_internal_send_queue * q, potr_internal_send_waiter *waiter));
    MOCK_METHOD(int, potr_internal_send_queue_waiter_wait_deferred,
                (potr_internal_send_queue * q, const potr_internal_send_waiter *waiter, cplat_timespan timeout));
    MOCK_METHOD(int, potr_internal_send_queue_waiter_end,
                (potr_internal_send_queue * q, potr_internal_send_waiter *waiter));
    MOCK_METHOD(void, potr_internal_send_queue_lock_push, (potr_internal_send_queue * q));
    MOCK_METHOD(void, potr_internal_send_queue_unlock_push, (potr_internal_send_queue * q));
    MOCK_METHOD(int, potr_internal_send_thread_start, (potr_context * ctx));
    MOCK_METHOD(void, potr_internal_send_thread_stop, (potr_context * ctx));
    MOCK_METHOD(int, potr_internal_start_connected_threads,
                (potr_context * ctx, int path_idx, uint64_t generation,
                 const potr_internal_connected_threads_ops *ops));
    MOCK_METHOD(void, potr_internal_sync_service_path_state_locked,
                (potr_context * ctx, const int *next_states, potr_internal_prepared_path_events *prepared));
    MOCK_METHOD(int, potr_internal_tcp_health_thread_start, (potr_context * ctx, int path_idx));
    MOCK_METHOD(void, potr_internal_tcp_health_thread_stop, (potr_context * ctx, int path_idx));
    MOCK_METHOD(void, potr_internal_tcp_health_thread_wake, (potr_context * ctx, int path_idx));
    MOCK_METHOD(void, potr_internal_tcp_health_thread_wake_all, (potr_context * ctx));
    MOCK_METHOD(int, potr_internal_tcp_recv_thread_start, (potr_context * ctx, int path_idx));
    MOCK_METHOD(void, potr_internal_tcp_recv_thread_stop, (potr_context * ctx, int path_idx));
    MOCK_METHOD(int, potr_internal_tcp_send_control_packet, (potr_context * ctx, const potr_packet *pkt));
    MOCK_METHOD(int, potr_internal_tcp_send_ping_now, (potr_context * ctx, int path_idx));
    MOCK_METHOD(int, potr_internal_tcp_announce_ping_state_locked, (potr_context * ctx, int path_idx));
    MOCK_METHOD(void, potr_internal_window_dispose, (potr_internal_window * win));
    MOCK_METHOD(int, potr_internal_window_init,
                (potr_internal_window * win, uint32_t initial_seq, uint16_t window_size, uint16_t max_payload));
    MOCK_METHOD(int, potr_internal_window_send_init,
                (potr_internal_window * win, uint32_t initial_seq, uint16_t window_size, uint16_t max_payload,
                 int can_resend));
    MOCK_METHOD(int, potr_internal_window_recv_pop, (potr_internal_window * win, potr_packet *packet));
    MOCK_METHOD(void, potr_internal_window_recv_reset, (potr_internal_window * win, uint32_t new_base_seq));
    MOCK_METHOD(int, potr_internal_window_recv_push, (potr_internal_window * win, const potr_packet *packet));
    MOCK_METHOD(int, potr_internal_window_send_get,
                (const potr_internal_window *win, uint32_t seq_num, potr_packet *packet_out));
    MOCK_METHOD(int, potr_internal_window_send_mark_resend,
                (potr_internal_window * win, uint32_t seq_num, const potr_internal_packet_session_hdr *requester));
    MOCK_METHOD(int, potr_internal_window_send_is_resend_marked, (const potr_internal_window *win, uint32_t seq_num));
    MOCK_METHOD(int, potr_internal_window_send_first_resend,
                (const potr_internal_window *win, uint32_t *seq_num_out,
                 potr_internal_packet_session_hdr *requester_out));
    MOCK_METHOD(void, potr_internal_window_send_clear_resend, (potr_internal_window * win, uint32_t seq_num));
    MOCK_METHOD(void, potr_internal_window_send_clear_all_resends, (potr_internal_window * win));
    MOCK_METHOD(int, potr_internal_window_send_push, (potr_internal_window * win, const potr_packet *packet));
    MOCK_METHOD(void, thread_recv_apply_remote_path_ping_state, (uint8_t *dst, const uint8_t *src, size_t count));
    MOCK_METHOD(int, thread_recv_authenticate_packet,
                (potr_context * ctx, potr_packet *pkt, const uint8_t *wire_hdr, const char *log_prefix, int path_idx));
    MOCK_METHOD(int, thread_recv_replay_packet,
                (potr_internal_replay_window * window, const potr_packet *packet, const uint8_t *wire_header));
    MOCK_METHOD(int, thread_recv_check_src_addr, (const potr_context *ctx, const cplat_ipv4_endpoint *sender));
    MOCK_METHOD(void, thread_recv_disconnect_peer_all_paths, (potr_context * ctx, potr_internal_peer_context *peer));
    MOCK_METHOD(void, thread_recv_disconnect_service_all_paths, (potr_context * ctx));
    MOCK_METHOD(int, thread_recv_dispatch_packet,
                (thread_recv_slot * slot, potr_packet *pkt, int path_idx, const cplat_ipv4_endpoint *sender,
                 const uint8_t *wire, size_t wire_size));
    MOCK_METHOD(void, thread_recv_fin_fire, (thread_recv_slot * slot, uint32_t fin_target_seq));
    MOCK_METHOD(void, thread_recv_fin_on_ack, (potr_context * ctx, uint32_t ack_num));
    MOCK_METHOD(thread_recv_fin_result, thread_recv_fin_on_packet,
                (thread_recv_slot * slot, const potr_packet *pkt, uint32_t *fin_target_seq_out));
    MOCK_METHOD(int, thread_recv_fin_pending_reached, (const thread_recv_slot *slot, uint32_t *fin_target_seq_out));
    MOCK_METHOD(int, thread_recv_session_adopt, (thread_recv_slot * slot, const potr_packet *pkt));
    MOCK_METHOD(int, thread_recv_set_all_path_ping_states,
                (cplat_atomic_u8 * states, size_t count, potr_ping_state next_state));
    MOCK_METHOD(int, thread_recv_set_path_ping_state, (cplat_atomic_u8 * state, potr_ping_state next_state));
    MOCK_METHOD(int, potr_internal_flow_control_resolve,
                (const potr_service_def *service, const potr_global_config *global, potr_role role,
                 const potr_time_setting *effective_health_interval, potr_internal_flow_control_config *config));
    MOCK_METHOD(int, potr_internal_flow_control_start, (potr_context * ctx));
    MOCK_METHOD(void, potr_internal_flow_control_stop, (potr_context * ctx));
    MOCK_METHOD(const potr_internal_trace_request_resource_ops *, potr_internal_flow_control_trace_resource_ops,
                (const potr_context *ctx));
    MOCK_METHOD(void, potr_internal_flow_control_sync_trace_resource, (potr_context * ctx, cplat_monotonic_time now));
    MOCK_METHOD(void, potr_internal_flow_control_sync_trace, (potr_context * ctx));
    MOCK_METHOD(int, potr_internal_flow_control_admit,
                (potr_context * ctx, potr_peer_id peer_id, uint32_t session_id, const cplat_utc_time *session_ts,
                 size_t size));
    MOCK_METHOD(void, potr_internal_flow_control_release, (potr_context * ctx, potr_peer_id peer_id, size_t size));
    MOCK_METHOD(void, potr_internal_flow_control_on_received,
                (potr_context * ctx, potr_peer_id peer_id, uint32_t session_id, const cplat_utc_time *session_ts,
                 uint32_t next_seq, int data_packet, size_t expanded_size));
    MOCK_METHOD(void, potr_internal_flow_control_tick, (potr_context * ctx, cplat_monotonic_time now));
    MOCK_METHOD(void, potr_internal_flow_control_on_peer_freed, (potr_context * ctx, potr_peer_id peer_id));
    MOCK_METHOD(void, potr_internal_flow_control_on_payload_limit,
                (potr_context * ctx, const potr_internal_peer_context *peer));
    MOCK_METHOD(int, potr_internal_flow_control_refused,
                (potr_context * ctx, potr_peer_id peer_id, uint32_t session_id, const cplat_utc_time *session_ts));
    MOCK_METHOD(void, potr_internal_flow_control_on_packet,
                (potr_context * ctx, struct potr_internal_peer_context *peer, const potr_packet *pkt));
    MOCK_METHOD(void, potr_internal_flow_control_send_query,
                (potr_context * ctx, struct potr_internal_peer_context *peer));
    MOCK_METHOD(void, potr_internal_flow_control_on_peer_packet,
                (potr_context * ctx, struct potr_internal_peer_context *peer, const potr_packet *pkt));
    MOCK_METHOD(int, potr_internal_flow_control_piggyback_limit,
                (potr_context * ctx, potr_peer_id peer_id, uint32_t *send_limit));
    MOCK_METHOD(void, potr_internal_flow_control_piggyback_complete,
                (potr_context * ctx, potr_peer_id peer_id, uint32_t send_limit, int sent));
    MOCK_METHOD(int, potr_internal_flow_control_suppressed,
                (potr_context * ctx, cplat_monotonic_time now, cplat_timespan *wait, uint32_t *allowance));
    MOCK_METHOD(int, potr_internal_flow_control_peer_state,
                (potr_context * ctx, potr_peer_id peer_id, cplat_monotonic_time now, int *deferred,
                 uint32_t *allowance));
    MOCK_METHOD(void, potr_internal_flow_control_peer_mark_blocking,
                (potr_context * ctx, potr_peer_id peer_id, cplat_monotonic_time now));
    MOCK_METHOD(void, potr_internal_flow_control_note_queue_full,
                (potr_context * ctx, potr_internal_optional_monotonic_time now));
    MOCK_METHOD(size_t, potr_internal_flow_control_collect_slow_peers_locked,
                (potr_context * ctx, cplat_monotonic_time now, potr_peer_id *out_peers, cplat_timespan *out_accum,
                 size_t max_out, potr_internal_optional_monotonic_time *next_check));
    MOCK_METHOD(void, potr_internal_flow_control_slow_peer_record_locked,
                (potr_context * ctx, uint32_t session_id, const cplat_utc_time *session_ts, cplat_monotonic_time now));
    MOCK_METHOD(int, potr_internal_flow_control_slow_peer_rejected_locked,
                (potr_context * ctx, uint32_t session_id, const cplat_utc_time *session_ts, cplat_monotonic_time now));
    MOCK_METHOD(int, potr_internal_packet_build_flow_control,
                (potr_packet * packet, const potr_internal_packet_session_hdr *shdr, uint8_t *payload,
                 potr_flow_control_state state, uint32_t send_limit, uint8_t reasons, uint32_t received_next,
                 uint32_t received_first));
    MOCK_METHOD(int, potr_internal_flow_control_report_limit,
                (potr_context * ctx, uint32_t *send_limit, uint32_t *max_allowance));
    MOCK_METHOD(int, potr_internal_send_queue_check_space, (potr_internal_send_queue * q, size_t entries));
    MOCK_METHOD(void, potr_internal_send_queue_wait_flow,
                (potr_internal_send_queue * q, uint64_t *generation, cplat_timespan timeout));
    MOCK_METHOD(void, potr_internal_send_queue_wake_flow, (potr_internal_send_queue * q));
    MOCK_METHOD(void, potr_internal_send_queue_request_resend, (potr_internal_send_queue * q));
    MOCK_METHOD(int, potr_internal_send_queue_take_resend, (potr_internal_send_queue * q));
    MOCK_METHOD(void, potr_internal_send_queue_finish_resend, (potr_internal_send_queue * q));
    MOCK_METHOD(int, potr_internal_send_queue_get_failure, (potr_internal_send_queue * q));
    MOCK_METHOD(size_t, potr_internal_send_queue_measure_packet,
                (potr_internal_send_queue * q, const potr_internal_payload_elem *first, size_t offset, int match_peer,
                 size_t packed_limit));
    MOCK_METHOD(uint64_t, potr_internal_send_queue_defer, (potr_internal_send_queue * q));
    MOCK_METHOD(void, potr_internal_send_queue_complete_deferred,
                (potr_internal_send_queue * q, uint64_t ticket, int result));
    MOCK_METHOD(int, potr_internal_receiver_flow_suppressed,
                (potr_context * ctx, cplat_monotonic_time now, uint32_t next_seq, size_t *tracked,
                 potr_internal_optional_monotonic_time *until_out, uint32_t *allowance_out));
    MOCK_METHOD(void, thread_recv_slot_deliver_payload_elem, (thread_recv_slot * slot, const potr_packet *elem));
    MOCK_METHOD(void, thread_recv_slot_init_ctx, (thread_recv_slot * slot, potr_context *ctx));
    MOCK_METHOD(void, thread_recv_slot_init_peer,
                (thread_recv_slot * slot, potr_context *ctx, potr_internal_peer_context *peer));
    MOCK_METHOD(void, thread_recv_sync_path_state, (thread_recv_slot * slot));
    MOCK_METHOD(void, thread_recv_wake_udp_interrupt_ping, (potr_context * ctx, int state_changed));
    MOCK_METHOD(void, thread_recv_window_check_reorder_timeout, (thread_recv_slot * slot));
    MOCK_METHOD(int, thread_recv_window_check_resend_timeout, (thread_recv_slot * slot));
    MOCK_METHOD(void, thread_recv_window_release_held, (thread_recv_slot * slot));
    MOCK_METHOD(void, thread_recv_window_on_nack, (thread_recv_slot * slot, const potr_packet *pkt));
    MOCK_METHOD(void, thread_recv_window_wait_fin_target, (thread_recv_slot * slot, int path_idx));

    MOCK_METHOD(void, potr_internal_trace_socket_failure_at,
                (const char *, int, cplat_trace_level, const cplat_error *, const char *));

    MOCK_METHOD(int, api_open_paths_unicast, (potr_context * ctx, potr_role role));

    MOCK_METHOD(int, api_open_paths_multicast, (potr_context * ctx, potr_role role));

    MOCK_METHOD(int, api_open_paths_broadcast, (potr_context * ctx, potr_role role));

    MOCK_METHOD(int, api_open_paths_unicast_bidir, (potr_context * ctx, potr_role role));

    MOCK_METHOD(int, api_open_paths_unicast_bidir_n1, (potr_context * ctx));

    MOCK_METHOD(int, api_open_paths_tcp, (potr_context * ctx, potr_role role));

    MOCK_METHOD(int, api_paths_resolve_ipv4, (const char *host, uint32_t *address_out));

    MOCK_METHOD(int, api_paths_parse_ipv4, (const char *text, uint32_t *address_out));

    MOCK_METHOD(int, thread_connect_read_first_packet,
                (cplat_socket fd, cplat_socket_watch *watch, cplat_socket_wait_cancel *cancel, uint8_t *buf,
                 size_t max_buf, size_t *len_out, cplat_timespan timeout));

    MOCK_METHOD(tcp_session_cmp, thread_connect_session_compare, (const potr_context *ctx, const potr_packet *pkt));

    MOCK_METHOD(cplat_socket, thread_connect_with_timeout,
                (potr_context * ctx, int path_idx, cplat_socket_wait_cancel *cancel, cplat_socket_watch **watch_out));

    MOCK_METHOD(int, thread_connect_peer_allowed,
                (const potr_context *ctx, int path_idx, const cplat_ipv4_endpoint *peer_addr));

    MOCK_METHOD(void, thread_recv_health_check_peers, (potr_context * ctx));

    MOCK_METHOD(potr_internal_optional_monotonic_time, thread_recv_health_check_slow_peers,
                (potr_context * ctx, cplat_monotonic_time now));

    MOCK_METHOD(void, thread_recv_health_check_service, (thread_recv_slot * slot));

    MOCK_METHOD(void, thread_recv_health_wake_tcp, (potr_context * ctx, int path_idx, int state_changed));

    MOCK_METHOD(int, potr_internal_path_group_select,
                (potr_context *, potr_internal_peer_context *, potr_internal_path_group_result *));
    MOCK_METHOD(uint32_t, potr_internal_payload_limit_from_packet,
                (const potr_internal_replay_window *window, const potr_packet *packet, const uint8_t *wire_header));
    MOCK_METHOD(int, potr_internal_payload_limit_observe,
                (cplat_atomic_u32 * limit, const potr_internal_replay_window *window, const potr_packet *packet,
                 const uint8_t *wire_header));
    MOCK_METHOD(int, potr_internal_receiver_accept, (potr_context *, const potr_packet *, const uint8_t *));
    MOCK_METHOD(int, thread_recv_report_tick, (potr_context *, cplat_monotonic_time));

    MOCK_METHOD(int, potr_internal_certificate_initialize, (potr_context * ctx, const potr_service_def *service));

    MOCK_METHOD(void, potr_internal_certificate_state_dispose, (potr_internal_certificate_state * state));

    MOCK_METHOD(void, potr_internal_certificate_dispose, (potr_context * ctx));

    MOCK_METHOD(int, potr_internal_certificate_receive,
                (potr_context * ctx, potr_packet *packet, const uint8_t *wire_header, const cplat_ipv4_endpoint *sender,
                 int path_idx));

    MOCK_METHOD(void, potr_internal_certificate_tick, (potr_context * ctx, cplat_monotonic_time now));

    MOCK_METHOD(int, potr_internal_certificate_key,
                (potr_context * ctx, const potr_internal_tx_session *session, const potr_packet *packet, int sending,
                 uint8_t *key, uint8_t *key_number_out));

    MOCK_METHOD(void, potr_internal_certificate_note_group_key,
                (potr_context * ctx, uint8_t key_number, int authenticated));

    MOCK_METHOD(int, potr_internal_certificate_take_group_key_stop, (potr_context * ctx));

    MOCK_METHOD(int, potr_internal_group_key_renewal_start, (potr_context * ctx));

    MOCK_METHOD(void, potr_internal_group_key_renewal_stop, (potr_context * ctx));

    MOCK_METHOD(void, potr_internal_group_key_renewal_request, (potr_context * ctx));

    MOCK_METHOD(int, potr_internal_auth_revocations_load,
                (const potr_internal_auth_credentials *credentials, potr_internal_auth_revocations **revocations_out));

    MOCK_METHOD(void, potr_internal_auth_revocations_dispose, (potr_internal_auth_revocations * revocations));

    MOCK_METHOD(void, potr_internal_auth_credentials_apply_revocations,
                (potr_internal_auth_credentials * credentials, potr_internal_auth_revocations *revocations));

    MOCK_METHOD(potr_internal_auth_revocation_state, potr_internal_auth_credentials_get_revocation_state,
                (const potr_internal_auth_credentials *credentials));

    MOCK_METHOD(int, potr_internal_auth_session_reverify, (potr_internal_auth_session * session));

    MOCK_METHOD(int, potr_internal_block_init, (potr_context * ctx));

    MOCK_METHOD(void, potr_internal_block_dispose, (potr_context * ctx));

    MOCK_METHOD(int, potr_internal_block_resolve,
                (const potr_context *ctx, const potr_block_peer *peer, size_t path_index,
                 potr_internal_block_target *target_out));

    MOCK_METHOD(int, potr_internal_block_add, (potr_context * ctx, const potr_internal_block_target *target));

    MOCK_METHOD(int, potr_internal_block_remove, (potr_context * ctx, const potr_internal_block_target *target));

    MOCK_METHOD(size_t, potr_internal_block_list, (potr_context * ctx, potr_block_info *items, size_t capacity));

    MOCK_METHOD(uint32_t, potr_internal_block_service_paths, (const potr_context *ctx));

    MOCK_METHOD(int, potr_internal_block_is_service_blocked, (const potr_context *ctx));

    MOCK_METHOD(void, potr_internal_block_add_pending, (potr_context * ctx, uint32_t paths));

    MOCK_METHOD(uint32_t, potr_internal_block_take_pending, (potr_context * ctx, uint32_t paths));

    MOCK_METHOD(uint32_t, potr_internal_block_peer_paths, (potr_context * ctx, const potr_internal_peer_context *peer));

    MOCK_METHOD(int, potr_internal_block_is_peer_blocked,
                (const potr_context *ctx, const potr_internal_peer_context *peer));

    MOCK_METHOD(uint32_t, potr_internal_block_station_paths,
                (potr_context * ctx, uint32_t member_id, uint32_t address));

    MOCK_METHOD(int, potr_internal_block_rejects_packet,
                (potr_context * ctx, const potr_packet *packet, int path_idx, uint32_t address, int has_peer));

    MOCK_METHOD(void, potr_internal_block_learn,
                (potr_context * ctx, const potr_internal_peer_context *peer, uint32_t member_id, int path_idx,
                 uint32_t address, uint32_t session_id, const cplat_utc_time *session_ts));

    MOCK_METHOD(int, potr_internal_block_is_destination_blocked,
                (potr_context * ctx, int path_idx, const cplat_ipv4_endpoint *endpoint));

    MOCK_METHOD(int, potr_internal_block_apply_initial,
                (potr_context * ctx, const potr_block_entry *blocks, size_t count));

    MOCK_METHOD(int, potr_internal_block_apply_add, (potr_context * ctx, const potr_internal_block_target *target));

    MOCK_METHOD(int, potr_internal_block_apply_remove, (potr_context * ctx, const potr_internal_block_target *target));

    MOCK_METHOD(int, potr_internal_block_apply_peer,
                (potr_context * ctx, potr_internal_peer_context *peer, cplat_monotonic_time now));

    MOCK_METHOD(void, thread_recv_block_apply, (thread_recv_slot * slot));

    MOCK_METHOD(void, potr_internal_group_key_renewal_dispose, (potr_context * ctx));

    MOCK_METHOD(void, potr_internal_group_key_renewal_wake, (potr_context * ctx));

    MOCK_METHOD(void, potr_internal_group_key_renewal_add_receiver_locked,
                (potr_context * ctx, potr_internal_certificate_state *state, cplat_monotonic_time now));

    MOCK_METHOD(void, potr_internal_group_key_renewal_acknowledge_locked,
                (potr_context * ctx, potr_internal_certificate_state *state, uint8_t number, cplat_monotonic_time now));

    MOCK_METHOD(void, potr_internal_group_key_renewal_restart_receiver_locked,
                (potr_context * ctx, potr_internal_certificate_state *state, potr_internal_receiver *receiver,
                 cplat_monotonic_time now));

    MOCK_METHOD(cplat_timespan, potr_internal_group_key_renewal_resend_interval, (const potr_context *ctx));

    MOCK_METHOD(void, potr_internal_group_send_block_fin,
                (potr_context * ctx, potr_internal_peer_context *peer, uint32_t paths));

    MOCK_METHOD(void, potr_internal_group_release_blocked_peer,
                (potr_context * ctx, potr_internal_peer_context *peer, cplat_monotonic_time now));

    MOCK_METHOD(const potr_internal_released_session_entry *, potr_internal_group_find_blocked_release,
                (const potr_context *ctx, potr_peer_id peer_id));

    MOCK_METHOD(void, potr_internal_send_queue_discard, (potr_internal_send_queue * q, int result));

    MOCK_METHOD(void, potr_internal_send_queue_discard_peer,
                (potr_internal_send_queue * q, potr_peer_id peer_id, int result));

    MOCK_METHOD(int, potr_internal_send_queue_is_current, (potr_internal_send_queue * q, uint64_t epoch));

    MOCK_METHOD(void, potr_internal_send_queue_end_connection, (potr_internal_send_queue * q));

    MOCK_METHOD(int, potr_internal_send_queue_discard_reason, (potr_internal_send_queue * q, uint64_t epoch));

    MOCK_METHOD(void, potr_internal_send_queue_inspect_inflight,
                (potr_internal_send_queue * q, size_t entries, int *has_accepted_end, int *has_unnotified));

    MOCK_METHOD(uint64_t, potr_internal_send_queue_drop_epoch, (potr_internal_send_queue * q));

    MOCK_METHOD(int, potr_internal_udp_sendto_fin,
                (potr_context * ctx, int path_idx, const void *buf, size_t size, const cplat_ipv4_endpoint *endpoint));

    MOCK_METHOD(int, potr_internal_udp_sendto_block_fin,
                (potr_context * ctx, int path_idx, const void *buf, size_t size, const cplat_ipv4_endpoint *endpoint));

    MOCK_METHOD(int, potr_internal_tcp_send_block_fin_locked,
                (potr_context * ctx, int path_idx, const void *buf, size_t size));

    MOCK_METHOD(void, potr_internal_window_send_discard, (potr_internal_window * win));

    MOCK_METHOD(void, potr_internal_certificate_group_connect,
                (potr_context * ctx, uint32_t member_id, cplat_monotonic_time now));

    MOCK_METHOD(void, potr_internal_certificate_group_forget, (potr_context * ctx, uint32_t member_id));

    MOCK_METHOD(void, potr_internal_certificate_send_group_key_locked,
                (potr_context * ctx, potr_internal_certificate_state *state, cplat_monotonic_time now));

    MOCK_METHOD(void, potr_internal_peer_send_ping, (potr_context * ctx, potr_internal_peer_context *peer));

    MOCK_METHOD(int, potr_internal_certificate_connect,
                (potr_context * ctx, cplat_socket socket, cplat_socket_watch *watch, cplat_socket_wait_cancel *cancel,
                 int path_idx, const potr_packet *first, const uint8_t *first_wire));

    // 通信記録
    MOCK_METHOD(int, potr_internal_trace_recorder_create,
                (const char *trace_path, int64_t service_id, potr_type type,
                 const potr_internal_trace_request_resource_ops *resource_ops,
                 potr_internal_trace_recorder **recorder_out));
    MOCK_METHOD(int, potr_internal_trace_recorder_get_capture,
                (const potr_internal_trace_recorder *recorder, potr_internal_trace_capture *capture_out));
    MOCK_METHOD(void, potr_internal_trace_recorder_record,
                (potr_internal_trace_recorder * recorder, const potr_internal_trace_record *record));
    MOCK_METHOD(int, potr_internal_trace_recorder_is_suppressing, (const potr_internal_trace_recorder *recorder));
    MOCK_METHOD(int, potr_internal_trace_recorder_is_recording, (const potr_internal_trace_recorder *recorder));
    MOCK_METHOD(void, potr_internal_trace_recorder_poll, (potr_internal_trace_recorder * recorder));
    MOCK_METHOD(void *, potr_internal_trace_recorder_take_request_resource, (potr_internal_trace_recorder * recorder));
    MOCK_METHOD(void, potr_internal_trace_recorder_begin_close, (potr_internal_trace_recorder * recorder));
    MOCK_METHOD(void, potr_internal_trace_recorder_close, (potr_internal_trace_recorder * recorder));
    MOCK_METHOD(void, potr_internal_trace_point_record_send,
                (potr_context * ctx, int path_idx, const potr_packet *plain_packet, const uint8_t *wire,
                 size_t wire_size, const cplat_ipv4_endpoint *endpoint, int send_result, int retransmit));
    MOCK_METHOD(void, potr_internal_trace_point_record_recv,
                (potr_context * ctx, int path_idx, const uint8_t *wire, size_t wire_size, const potr_packet *packet,
                 const cplat_ipv4_endpoint *endpoint, int result));

    // Auth mock methods
    MOCK_METHOD(int, potr_internal_auth_credentials_create,
                (const potr_internal_auth_config *config, potr_internal_auth_transport transport,
                 potr_internal_auth_credentials **credentials_out));
    MOCK_METHOD(void, potr_internal_auth_credentials_dispose, (potr_internal_auth_credentials * credentials));
    MOCK_METHOD(int, potr_internal_auth_credentials_measure_certificate_list,
                (const potr_internal_auth_credentials *credentials, size_t *count_out, size_t *size_out));
    MOCK_METHOD(int, potr_internal_auth_session_create,
                (const potr_internal_auth_credentials *credentials, potr_internal_auth_role role,
                 size_t max_record_size, potr_internal_auth_session **session_out));
    MOCK_METHOD(void, potr_internal_auth_session_dispose, (potr_internal_auth_session * session));
    MOCK_METHOD(int, potr_internal_auth_session_receive,
                (potr_internal_auth_session * session, const uint8_t *in, size_t in_size,
                 potr_internal_auth_state *state_out));
    MOCK_METHOD(int, potr_internal_auth_session_take_output,
                (potr_internal_auth_session * session, uint8_t *out, size_t out_capacity, size_t *out_size_out));
    MOCK_METHOD(int, potr_internal_auth_session_get_timeout,
                (potr_internal_auth_session * session, int *has_timeout_out, cplat_timespan *timeout_out));
    MOCK_METHOD(int, potr_internal_auth_session_handle_timeout,
                (potr_internal_auth_session * session, potr_internal_auth_state *state_out));
    MOCK_METHOD(int, potr_internal_auth_session_export_keys,
                (potr_internal_auth_session * session, const uint8_t *context, size_t context_size,
                 uint8_t *client_to_server_key, uint8_t *server_to_client_key));
    MOCK_METHOD(const char *, potr_internal_auth_session_failure_reason, (const potr_internal_auth_session *session));

    // Public API mock methods
    MOCK_METHOD(int, potr_service_open_from_config,
                (const char *config_path, int64_t service_id, potr_role role, uint32_t member_id,
                 const char *const *bind_addrs, size_t bind_addr_count, const potr_block_entry *blocks,
                 size_t block_count, potr_recv_fn callback, potr_context **handle));
    MOCK_METHOD(int, potr_service_get_type, (const char *config_path, int64_t service_id, potr_type *type));
    MOCK_METHOD(int, potr_service_send,
                (potr_context * handle, potr_peer_id peer_id, const void *data, size_t size, int flags,
                 potr_send_results *results));
    MOCK_METHOD(int, potr_service_close, (potr_context * handle));
    MOCK_METHOD(int, potr_member_id_resolve_from_config,
                (const char *config_path, int64_t service_id, uint32_t *member_id_out));
    MOCK_METHOD(int, potr_peer_find_by_member, (potr_context * handle, uint32_t member_id, potr_peer_id *peer_id_out));
    MOCK_METHOD(int, potr_peer_get_info, (potr_context * handle, potr_peer_id peer_id, potr_peer_info *info_out));
    MOCK_METHOD(int, potr_peer_connect, (potr_context * handle, const potr_block_peer *peer));
    MOCK_METHOD(int, potr_service_block, (potr_context * handle, const potr_block_peer *peer, size_t path_index));
    MOCK_METHOD(int, potr_service_unblock, (potr_context * handle, const potr_block_peer *peer, size_t path_index));
    MOCK_METHOD(int, potr_service_get_blocks,
                (potr_context * handle, potr_block_info *items, size_t capacity, size_t *total));
    MOCK_METHOD(int, potr_service_renew_group_key, (potr_context * handle));

    // GROUP (Phase 3) mock methods
    MOCK_METHOD(int, potr_internal_certificate_key_for_peer,
                (potr_context * ctx, const struct potr_internal_peer_context *peer, int sending, uint8_t *key));
    MOCK_METHOD(int, potr_internal_packet_seal_for_group_peer,
                (potr_context * ctx, const struct potr_internal_peer_context *peer, const potr_packet *packet,
                 uint8_t *wire, size_t *wire_size));
    MOCK_METHOD(int, potr_internal_send_queue_push_wait_epoch,
                (potr_internal_send_queue * q, potr_peer_id peer_id, uint64_t peer_drop_epoch, uint16_t flags,
                 const void *payload, uint16_t payload_size, cplat_atomic_i32 *running));
    MOCK_METHOD(int, potr_internal_send_queue_push_epoch,
                (potr_internal_send_queue * q, potr_peer_id peer_id, uint64_t drop_epoch, uint16_t flags,
                 const void *payload, uint16_t payload_size));
    MOCK_METHOD(potr_internal_peer_context *, potr_internal_peer_create_group_fixed,
                (potr_context * ctx, const potr_internal_group_member *member));
    MOCK_METHOD(potr_internal_peer_context *, potr_internal_peer_create_group_range,
                (potr_context * ctx, uint32_t member_id, const cplat_ipv4_endpoint *sender_addr, int path_idx,
                 int *full_out));
    MOCK_METHOD(int, potr_internal_peer_ensure_recv_state, (potr_context * ctx, potr_internal_peer_context *peer));
    MOCK_METHOD(void, potr_internal_peer_rebase_recv_window, (potr_internal_peer_context * peer, uint32_t seq_num));
    MOCK_METHOD(void, potr_internal_peer_release_recv_state, (potr_internal_peer_context * peer));
    MOCK_METHOD(void, potr_internal_recv_release_held, (potr_context * ctx, potr_internal_peer_context *peer));
    MOCK_METHOD(void, potr_internal_recv_report_oversized,
                (potr_context * ctx, int path_idx, const uint8_t *wire, const cplat_ipv4_endpoint *sender));
    MOCK_METHOD(potr_internal_peer_context *, potr_internal_peer_find_group_fixed,
                (const potr_context *ctx, uint32_t member_id));
    MOCK_METHOD(potr_internal_peer_context *, potr_internal_peer_find_group_by_session,
                (const potr_context *ctx, uint32_t member_id, uint32_t session_id, const cplat_utc_time *session_ts));
    MOCK_METHOD(potr_internal_peer_context *, potr_internal_peer_find_group_range_by_learned_addr,
                (const potr_context *ctx, uint32_t member_id, int path_idx, const cplat_ipv4_endpoint *sender_addr));
    MOCK_METHOD(int, potr_internal_group_check_released_session,
                (potr_context * ctx, uint32_t member_id, uint32_t session_id, const cplat_utc_time *session_ts,
                 const potr_internal_u128 *full_counter, cplat_monotonic_time now,
                 potr_internal_released_session_entry *expired_out));
    MOCK_METHOD(void, potr_internal_group_record_released_session,
                (potr_context * ctx, potr_internal_released_kind kind, uint32_t member_id, uint32_t session_id,
                 const cplat_utc_time *session_ts, potr_internal_u128 max_counter, cplat_monotonic_time now));
    MOCK_METHOD(void, potr_internal_group_mark_fixed_released,
                (potr_context * ctx, potr_internal_peer_context *peer, potr_internal_released_kind kind,
                 cplat_monotonic_time now));
    MOCK_METHOD(void, potr_internal_group_send_fin_to_peer, (potr_context * ctx, potr_internal_peer_context *peer));
    MOCK_METHOD(cplat_monotonic_time, potr_internal_group_released_deadline,
                (const potr_context *ctx, cplat_monotonic_time now));
    MOCK_METHOD(int, potr_internal_auth_session_set_expected_peer_name,
                (potr_internal_auth_session * session, const char *name));
    MOCK_METHOD(int, api_open_paths_unicast_raw_group, (potr_context * ctx));
    MOCK_METHOD(int, api_group_retry_unbound_paths, (potr_context * ctx, cplat_monotonic_time now));
    MOCK_METHOD(int, thread_recv_update_path_health, (thread_recv_slot * slot, int path_idx));
    MOCK_METHOD(int, thread_recv_window_accept_outer, (thread_recv_slot * slot, const potr_packet *pkt, int path_idx));
    MOCK_METHOD(void, thread_recv_window_scan_ping_gap,
                (thread_recv_slot * slot, const potr_packet *pkt, int path_idx));

    MOCK_METHOD(void, api_confirm_udp_delivery, (potr_context * ctx));
    MOCK_METHOD(int, api_decide_udp_close_result, (potr_context * ctx));
    MOCK_METHOD(potr_internal_receive_notice, potr_internal_receive_notice_from_packet,
                (const potr_packet *packet, uint8_t reasons));
    MOCK_METHOD(int, potr_internal_delivery_accept_single,
                (potr_internal_delivery * delivery, const potr_internal_receive_notice *notice, uint32_t next_seq,
                 cplat_monotonic_time now, potr_internal_undelivered_reason *reason_out));
    MOCK_METHOD(int, potr_internal_delivery_accept_shared,
                (potr_internal_delivery * delivery, const potr_internal_receive_notice *notice, uint32_t next_seq,
                 cplat_monotonic_time now));
    MOCK_METHOD(void, potr_internal_delivery_accept_fin,
                (potr_internal_delivery * delivery, const potr_packet *packet, uint32_t next_seq));
    MOCK_METHOD(void, potr_internal_delivery_accept_limit,
                (potr_internal_delivery * delivery, uint32_t send_limit, uint32_t window_size, uint32_t next_seq));
    MOCK_METHOD(void, potr_internal_delivery_notify, (potr_context * ctx));
    MOCK_METHOD(void, potr_internal_mark_undelivered, (potr_context * ctx));
    MOCK_METHOD(void, potr_internal_report_undelivered,
                (potr_context * ctx, potr_peer_id peer_id, potr_internal_undelivered_reason reason,
                 uint32_t confirmed_seq, uint32_t next_seq));
    MOCK_METHOD(void, potr_internal_receive_start_adopt,
                (potr_internal_receive_start * start, uint32_t session_id, const cplat_utc_time *session_ts,
                 uint32_t first_seq));
    MOCK_METHOD(void, potr_internal_receive_start_advance, (potr_internal_receive_start * start, uint32_t next_seq));
    MOCK_METHOD(uint32_t, potr_internal_receive_start_fin_seq, (const potr_internal_receive_start *start));
    MOCK_METHOD(int, potr_internal_packet_build_flow_control_query,
                (potr_packet * packet, const potr_internal_packet_session_hdr *shdr, uint8_t *payload,
                 uint32_t next_seq, uint32_t window_size, const potr_internal_packet_session_hdr *receivers,
                 size_t count));
    MOCK_METHOD(void, potr_internal_window_send_record_resend,
                (potr_internal_window * win, uint32_t seq_num, potr_internal_nack_sent sent,
                 cplat_monotonic_time sent_at));
    MOCK_METHOD(const potr_internal_response_record *, potr_internal_window_send_resend_record,
                (const potr_internal_window *win, uint32_t seq_num));
    MOCK_METHOD(size_t, potr_internal_receiver_query_list,
                (potr_context * ctx, cplat_monotonic_time now, uint32_t next_seq,
                 potr_internal_packet_session_hdr *list, size_t capacity));
    MOCK_METHOD(size_t, potr_internal_receiver_unconfirmed_list,
                (potr_context * ctx, cplat_monotonic_time now, uint32_t next_seq, size_t *position,
                 potr_internal_packet_session_hdr *list, size_t capacity));
    MOCK_METHOD(potr_internal_receiver_close_status, potr_internal_receiver_get_close_status,
                (potr_context * ctx, cplat_monotonic_time now, uint32_t next_seq,
                 potr_internal_optional_monotonic_time *until_out));
    MOCK_METHOD(int, potr_internal_receiver_requester_state,
                (potr_context * ctx, const potr_internal_packet_session_hdr *requester,
                 potr_internal_requester_state *state_out));
    MOCK_METHOD(void, potr_internal_receiver_record_reject,
                (potr_context * ctx, const potr_internal_packet_session_hdr *requester, uint32_t seq_num,
                 potr_internal_nack_sent sent, cplat_monotonic_time sent_at));
    MOCK_METHOD(int, potr_internal_receiver_is_silent, (potr_context * ctx));
    MOCK_METHOD(void, thread_recv_session_advance_receive, (thread_recv_slot * slot, uint32_t next_seq));
    MOCK_METHOD(void, potr_internal_flow_control_on_window_size,
                (potr_context * ctx, potr_peer_id peer_id, uint32_t session_id, const cplat_utc_time *session_ts,
                 uint32_t window_size));
    MOCK_METHOD(void, potr_internal_flow_control_on_receive_start,
                (potr_context * ctx, potr_peer_id peer_id, const potr_internal_receive_start *start,
                 uint32_t next_seq));
    MOCK_METHOD(void, potr_internal_flow_control_send_receiver_query,
                (potr_context * ctx, const potr_internal_packet_session_hdr *receivers, size_t count));
    MOCK_METHOD(size_t, potr_internal_flow_control_query_capacity, (const potr_context *ctx));
    MOCK_METHOD(int, potr_internal_flow_control_query_is_addressed, (const potr_context *ctx, const potr_packet *pkt));

    MOCK_METHOD(int, potr_internal_receive_start_mark_lost, (potr_internal_receive_start * start, uint32_t lost_seq));
    MOCK_METHOD(void, thread_recv_session_note_lost_data,
                (thread_recv_slot * slot, uint32_t lost_seq, const char *reason));
    MOCK_METHOD(void, thread_recv_session_discard_fragments, (thread_recv_slot * slot));

    Mock_porter();
    virtual ~Mock_porter();
};

extern Mock_porter *_mock_porter;

#endif /* MOCK_PORTER_H */
