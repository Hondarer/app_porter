#include <cplat/base/platform.h>

#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_porter.h>
#include <climits>

Mock_porter *_mock_porter = nullptr;

Mock_porter::Mock_porter()
{
    ON_CALL(*this, thread_recv_session_discard_fragments(_)).WillByDefault(Return());
    ON_CALL(*this, thread_recv_session_note_lost_data(_, _, _)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_receive_start_mark_lost(_, _)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_flow_control_query_is_addressed(_, _)).WillByDefault(Return(1));
    ON_CALL(*this, potr_internal_flow_control_query_capacity(_))
        .WillByDefault(Return((size_t)POTR_FLOW_CONTROL_QUERY_RECEIVER_MAX));
    ON_CALL(*this, potr_internal_flow_control_send_receiver_query(_, _, _)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_flow_control_on_receive_start(_, _, _, _)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_flow_control_on_window_size(_, _, _, _, _)).WillByDefault(Return());
    ON_CALL(*this, thread_recv_session_advance_receive(_, _)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_receiver_is_silent(_)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_receiver_record_reject(_, _, _, _, _)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_receiver_requester_state(_, _, _)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_receiver_get_close_status(_, _, _, _))
        .WillByDefault(Return(potr_internal_receiver_close_status{}));
    ON_CALL(*this, potr_internal_receiver_unconfirmed_list(_, _, _, _, _, _)).WillByDefault(Return(0U));
    ON_CALL(*this, potr_internal_receiver_stalled_list(_, _, _, _)).WillByDefault(Return(0U));
    ON_CALL(*this, potr_internal_window_send_resend_record(_, _)).WillByDefault(Return(nullptr));
    ON_CALL(*this, potr_internal_window_send_record_resend(_, _, _, _)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_packet_build_flow_control_query(_, _, _, _, _, _, _)).WillByDefault(Return(POTR_OK));
    ON_CALL(*this, potr_internal_receive_start_fin_seq(_)).WillByDefault(Return(0U));
    ON_CALL(*this, potr_internal_receive_start_advance(_, _)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_receive_start_adopt(_, _, _, _)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_report_undelivered(_, _, _, _, _)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_mark_undelivered(_)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_delivery_notify(_)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_delivery_accept_limit(_, _, _, _)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_delivery_accept_fin(_, _, _)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_delivery_accept_shared(_, _, _, _)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_delivery_accept_single(_, _, _, _, _)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_receive_notice_from_packet(_, _))
        .WillByDefault(Return(potr_internal_receive_notice{}));
    ON_CALL(*this, api_decide_udp_close_result(_)).WillByDefault(Return(POTR_OK));
    ON_CALL(*this, api_confirm_udp_delivery(_)).WillByDefault(Return());
    ON_CALL(*this, api_open_paths_unicast(_, _)).WillByDefault(Return(0));
    ON_CALL(*this, api_open_paths_multicast(_, _)).WillByDefault(Return(0));
    ON_CALL(*this, api_open_paths_broadcast(_, _)).WillByDefault(Return(0));
    ON_CALL(*this, api_open_paths_unicast_bidir(_, _)).WillByDefault(Return(0));
    ON_CALL(*this, api_open_paths_unicast_bidir_n1(_)).WillByDefault(Return(0));
    ON_CALL(*this, api_open_paths_tcp(_, _)).WillByDefault(Return(0));
    ON_CALL(*this, api_paths_resolve_ipv4(_, _)).WillByDefault(Return(0));
    ON_CALL(*this, api_paths_parse_ipv4(_, _)).WillByDefault(Return(0));
    ON_CALL(*this, thread_connect_read_first_packet(_, _, _, _, _, _, _)).WillByDefault(Return(0));
    ON_CALL(*this, thread_connect_session_compare(_, _)).WillByDefault(Return(TCP_SESSION_NEW));
    ON_CALL(*this, thread_connect_with_timeout(_, _, _, _)).WillByDefault(Return(CPLAT_INVALID_SOCKET));
    ON_CALL(*this, thread_connect_peer_allowed(_, _, _)).WillByDefault(Return(1));
    ON_CALL(*this, thread_recv_health_check_peers(_)).WillByDefault(Return());
    ON_CALL(*this, thread_recv_health_check_service(_)).WillByDefault(Return());
    ON_CALL(*this, thread_recv_health_wake_tcp(_, _, _)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_path_group_select(_, _, _))
        .WillByDefault(
            [](potr_context *, potr_internal_peer_context *, potr_internal_path_group_result *selection)
            {
                *selection = {};
                selection->data_paths = UINT8_MAX;
                selection->selected_paths = UINT8_MAX;
                return POTR_OK;
            });
    ON_CALL(*this, potr_internal_receiver_accept(_, _, _)).WillByDefault(Return(POTR_OK));
    ON_CALL(*this, thread_recv_report_tick(_, _)).WillByDefault(Return(POTR_OK));

    ON_CALL(*this, potr_internal_certificate_initialize(_, _)).WillByDefault(Return(POTR_OK));

    ON_CALL(*this, potr_internal_certificate_state_dispose(_)).WillByDefault(Return());

    ON_CALL(*this, potr_internal_certificate_dispose(_)).WillByDefault(Return());

    ON_CALL(*this, potr_internal_certificate_receive(_, _, _, _, _)).WillByDefault(Return(POTR_ERR_NOT_FOUND));

    ON_CALL(*this, potr_internal_certificate_tick(_, _)).WillByDefault(Return());

    ON_CALL(*this, potr_internal_certificate_key(_, _, _, _, _, _)).WillByDefault(Return(POTR_ERR_DISCONNECTED));

    ON_CALL(*this, potr_internal_certificate_note_group_key(_, _, _)).WillByDefault(Return());

    ON_CALL(*this, potr_internal_certificate_take_group_key_stop(_)).WillByDefault(Return(0));

    ON_CALL(*this, potr_internal_group_key_renewal_start(_)).WillByDefault(Return(POTR_OK));

    ON_CALL(*this, potr_internal_group_key_renewal_stop(_)).WillByDefault(Return());

    ON_CALL(*this, potr_internal_group_key_renewal_request(_)).WillByDefault(Return());

    ON_CALL(*this, potr_internal_auth_revocations_load(_, _)).WillByDefault(Return(POTR_OK));

    ON_CALL(*this, potr_internal_auth_revocations_dispose(_)).WillByDefault(Return());

    ON_CALL(*this, potr_internal_auth_credentials_apply_revocations(_, _)).WillByDefault(Return());

    ON_CALL(*this, potr_internal_auth_credentials_get_revocation_state(_))
        .WillByDefault(Return(POTR_INTERNAL_AUTH_REVOCATION_STATE_NO_LIMIT));

    ON_CALL(*this, potr_internal_auth_session_reverify(_)).WillByDefault(Return(POTR_OK));

    ON_CALL(*this, potr_internal_block_init(_)).WillByDefault(Return(POTR_OK));

    ON_CALL(*this, potr_internal_block_dispose(_)).WillByDefault(Return());

    ON_CALL(*this, potr_internal_block_resolve(_, _, _, _)).WillByDefault(Return(POTR_OK));

    ON_CALL(*this, potr_internal_block_add(_, _)).WillByDefault(Return(POTR_OK));

    ON_CALL(*this, potr_internal_block_remove(_, _)).WillByDefault(Return(POTR_OK));

    ON_CALL(*this, potr_internal_block_list(_, _, _)).WillByDefault(Return(0U));

    ON_CALL(*this, potr_internal_block_service_paths(_)).WillByDefault(Return(0U));

    ON_CALL(*this, potr_internal_block_is_service_blocked(_)).WillByDefault(Return(0));

    ON_CALL(*this, potr_internal_block_add_pending(_, _)).WillByDefault(Return());

    ON_CALL(*this, potr_internal_block_take_pending(_, _)).WillByDefault(Return(0U));

    ON_CALL(*this, potr_internal_block_peer_paths(_, _)).WillByDefault(Return(0U));

    ON_CALL(*this, potr_internal_block_is_peer_blocked(_, _)).WillByDefault(Return(0));

    ON_CALL(*this, potr_internal_block_station_paths(_, _, _)).WillByDefault(Return(0U));

    ON_CALL(*this, potr_internal_block_rejects_packet(_, _, _, _, _)).WillByDefault(Return(0));

    ON_CALL(*this, potr_internal_block_learn(_, _, _, _, _, _, _)).WillByDefault(Return());

    ON_CALL(*this, potr_internal_block_is_destination_blocked(_, _, _)).WillByDefault(Return(0));

    ON_CALL(*this, potr_internal_block_apply_initial(_, _, _)).WillByDefault(Return(POTR_OK));

    ON_CALL(*this, potr_internal_block_apply_add(_, _)).WillByDefault(Return(POTR_OK));

    ON_CALL(*this, potr_internal_block_apply_remove(_, _)).WillByDefault(Return(POTR_OK));

    ON_CALL(*this, potr_internal_block_apply_peer(_, _, _)).WillByDefault(Return(0));

    ON_CALL(*this, thread_recv_block_apply(_)).WillByDefault(Return());

    ON_CALL(*this, potr_internal_group_key_renewal_dispose(_)).WillByDefault(Return());

    ON_CALL(*this, potr_internal_group_key_renewal_wake(_)).WillByDefault(Return());

    ON_CALL(*this, potr_internal_group_key_renewal_add_receiver_locked(_, _, _)).WillByDefault(Return());

    ON_CALL(*this, potr_internal_group_key_renewal_acknowledge_locked(_, _, _, _)).WillByDefault(Return());

    ON_CALL(*this, potr_internal_group_key_renewal_restart_receiver_locked(_, _, _, _)).WillByDefault(Return());

    ON_CALL(*this, potr_internal_group_key_renewal_resend_interval(_)).WillByDefault(Return(cplat_timespan_zero()));

    ON_CALL(*this, potr_internal_group_send_block_fin(_, _, _)).WillByDefault(Return());

    ON_CALL(*this, potr_internal_group_release_blocked_peer(_, _, _)).WillByDefault(Return());

    ON_CALL(*this, potr_internal_group_find_blocked_release(_, _)).WillByDefault(Return(nullptr));

    ON_CALL(*this, potr_internal_send_queue_discard(_, _)).WillByDefault(Return());

    ON_CALL(*this, potr_internal_send_queue_discard_peer(_, _, _)).WillByDefault(Return());

    ON_CALL(*this, potr_internal_send_queue_is_current(_, _)).WillByDefault(Return(1));

    ON_CALL(*this, potr_internal_send_queue_end_connection(_)).WillByDefault(Return());

    ON_CALL(*this, potr_internal_send_queue_discard_reason(_, _)).WillByDefault(Return(POTR_ERR_DISCONNECTED));

    ON_CALL(*this, potr_internal_send_queue_inspect_inflight(_, _, _, _))
        .WillByDefault(DoAll(SetArgPointee<2>(0), SetArgPointee<3>(0)));

    ON_CALL(*this, potr_internal_send_queue_drop_epoch(_)).WillByDefault(Return(0U));

    ON_CALL(*this, potr_internal_udp_sendto_fin(_, _, _, _, _)).WillByDefault(Return(POTR_OK));
    ON_CALL(*this, potr_internal_udp_sendto_block_fin(_, _, _, _, _)).WillByDefault(Return(POTR_OK));

    ON_CALL(*this, potr_internal_tcp_send_block_fin_locked(_, _, _, _)).WillByDefault(Return(POTR_OK));

    ON_CALL(*this, potr_internal_window_send_discard(_)).WillByDefault(Return());

    ON_CALL(*this, potr_internal_certificate_group_connect(_, _, _)).WillByDefault(Return());

    ON_CALL(*this, potr_internal_certificate_group_forget(_, _)).WillByDefault(Return());

    ON_CALL(*this, potr_internal_certificate_send_group_key_locked(_, _, _)).WillByDefault(Return());

    ON_CALL(*this, potr_internal_peer_send_ping(_, _)).WillByDefault(Return());

    ON_CALL(*this, potr_internal_certificate_connect(_, _, _, _, _, _, _)).WillByDefault(Return(POTR_OK));

    // 通信記録: 既定では recorder を作らず (NULL を返し)、記録を受け付けない。
    ON_CALL(*this, potr_internal_trace_recorder_create(_, _, _, _, _))
        .WillByDefault(
            [](const char *, int64_t, potr_type, const potr_internal_trace_request_resource_ops *,
               potr_internal_trace_recorder **recorder_out)
            {
                if (recorder_out != nullptr)
                {
                    *recorder_out = nullptr;
                }

                return POTR_OK;
            });
    ON_CALL(*this, potr_internal_trace_recorder_get_capture(_, _))
        .WillByDefault(
            [](const potr_internal_trace_recorder *, potr_internal_trace_capture *capture_out)
            {
                if (capture_out != nullptr)
                {
                    *capture_out = {};
                }

                return 0;
            });
    ON_CALL(*this, potr_internal_trace_recorder_record(_, _)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_trace_recorder_is_suppressing(_)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_trace_recorder_is_recording(_)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_trace_recorder_poll(_)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_trace_recorder_take_request_resource(_)).WillByDefault(Return(nullptr));
    ON_CALL(*this, potr_internal_trace_recorder_begin_close(_)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_trace_recorder_close(_)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_trace_point_record_send(_, _, _, _, _, _, _, _)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_trace_point_record_recv(_, _, _, _, _, _, _)).WillByDefault(Return());

    // peer table
    ON_CALL(*this, potr_internal_peer_find_by_id(_, _)).WillByDefault(Return(nullptr));
    ON_CALL(*this, potr_internal_peer_send_fin(_, _)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_peer_free(_, _)).WillByDefault(Return());

    // trace
    ON_CALL(*this, potr_internal_trace_get()).WillByDefault(Return(nullptr));
    ON_CALL(*this, potr_tracer_get()).WillByDefault(Return(nullptr));

    ON_CALL(*this, api_context_dispose_resources(_)).WillByDefault(Return());
    ON_CALL(*this, api_context_dispose_tcp_sync(_)).WillByDefault(Return());
    ON_CALL(*this, api_open_paths_by_type(_, _)).WillByDefault(Return(0));
    ON_CALL(*this, api_service_open_validated(_, _, _, _, _, _, _, _, _, _, _)).WillByDefault(Return(POTR_OK));
    ON_CALL(*this, api_setup_dest_addr(_, _)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_callback_emit(_, _, _, _, _)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_callback_mutex_dispose(_)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_callback_mutex_init(_)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_comm_recv_thread_start(_)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_comm_recv_thread_stop(_)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_connect_thread_start(_)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_connect_thread_stop(_)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_copy_tcp_path_states(_, _)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_emit_service_path_events_locked(_, _)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_in_own_callback(_)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_health_thread_start(_)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_health_thread_stop(_)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_health_thread_wake(_)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_packet_build_fin(_, _, _)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_packet_build_packed(_, _, _, _, _, _)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_packet_build_ping(_, _, _, _, _, _)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_packet_parse(_, _, _)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_packet_unpack_next(_, _, _)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_packet_wire_size(_)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_peer_create(_, _, _)).WillByDefault(Return(nullptr));
    ON_CALL(*this, potr_internal_peer_find_by_session(_, _, _)).WillByDefault(Return(nullptr));
    ON_CALL(*this, potr_internal_peer_path_clear(_, _, _)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_peer_table_dispose(_)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_peer_table_init(_)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_peer_table_send_fin(_)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_result_from_error(_)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_result_from_socket_result(_, _)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_send_queue_abort(_, _)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_send_queue_complete(_)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_send_queue_complete_failed(_, _)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_send_queue_dispose(_)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_send_queue_has_unsent(_)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_send_queue_count_unsent(_)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_send_queue_init(_, _, _)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_send_queue_peek(_, _)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_send_queue_peek_timed(_, _, _)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_send_queue_pop(_, _, _)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_send_queue_shutdown(_)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_send_queue_try_pop(_, _)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_send_queue_wait_drained(_)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_send_queue_wait_drained_until(_, _)).WillByDefault(Return(POTR_OK));
    ON_CALL(*this, potr_internal_close_deadline_publish(_)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_close_is_expired(_)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_close_remaining(_, _, _))
        .WillByDefault(
            [](potr_context *, int *has_deadline_out, cplat_timespan *remaining_out)
            {
                if (has_deadline_out != nullptr)
                {
                    *has_deadline_out = 0;
                }
                if (remaining_out != nullptr)
                {
                    *remaining_out = cplat_timespan_infinity();
                }
                return POTR_OK;
            });
    ON_CALL(*this, potr_internal_health_send_data_record(_, _, _)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_tcp_conn_request_close(_, _, _)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_tcp_conn_request_close_all(_)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_tcp_connect_prep_stop(_)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_tcp_conn_release(_, _, _)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_tcp_conn_set_drain_all(_, _)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_tcp_conn_drain(_, _)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_udp_sendto(_, _, _, _, _, _)).WillByDefault(Return(POTR_OK));
    ON_CALL(*this, potr_internal_udp_sendto_multi(_, _, _, _, _))
        .WillByDefault(
            [](potr_context *, int, const cplat_socket_datagram *, size_t count, int *results_out)
            {
                for (size_t i = 0U; i < count; i++)
                {
                    results_out[i] = POTR_OK;
                }
                return POTR_OK;
            });
    ON_CALL(*this, potr_internal_tcp_send_all_locked(_, _, _, _, _, _)).WillByDefault(Return(POTR_OK));
    ON_CALL(*this, potr_internal_send_limiter_init(_, _, _)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_send_limiter_dispose(_)).WillByDefault(Return());
    // 送信の速さの制限: 既定では、待たずに送ってよいものとする。
    ON_CALL(*this, potr_internal_send_limiter_check(_, _, _, _))
        .WillByDefault(
            [](potr_internal_send_limiter *, size_t, size_t *available_out, cplat_timespan *wait_out)
            {
                *available_out = SIZE_MAX;
                *wait_out = cplat_timespan{0, 0};
                return POTR_OK;
            });
    ON_CALL(*this, potr_internal_send_limiter_consume(_, _)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_tcp_send_all(_, _, _, _, _, _)).WillByDefault(Return(POTR_OK));
    ON_CALL(*this, potr_internal_tcp_check_writable(_, _)).WillByDefault(Return(POTR_OK));
    ON_CALL(*this, potr_internal_count_sent_size(_, _)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_tcp_frame_reader_reset(_)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_tcp_frame_reader_step(_, _, _, _, _, _)).WillByDefault(Return(POTR_OK));
    ON_CALL(*this, potr_internal_send_queue_waiter_begin(_, _, _)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_send_queue_waiter_wait(_, _)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_send_queue_waiter_wait_deferred(_, _, _)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_send_queue_waiter_end(_, _)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_send_queue_lock_push(_)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_send_queue_unlock_push(_)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_send_thread_start(_)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_send_thread_stop(_)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_start_connected_threads(_, _, _, _)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_sync_service_path_state_locked(_, _, _)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_tcp_health_thread_start(_, _)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_tcp_health_thread_stop(_, _)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_tcp_health_thread_wake(_, _)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_tcp_health_thread_wake_all(_)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_tcp_recv_thread_start(_, _)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_tcp_recv_thread_stop(_, _)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_tcp_send_control_packet(_, _)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_tcp_send_ping_now(_, _)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_tcp_announce_ping_state_locked(_, _)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_window_dispose(_)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_window_init(_, _, _, _)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_window_send_init(_, _, _, _, _)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_window_recv_pop(_, _)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_window_recv_reset(_, _)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_window_recv_push(_, _)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_window_send_get(_, _, _)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_window_send_mark_resend(_, _, _)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_window_send_is_resend_marked(_, _)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_window_send_first_resend(_, _, _)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_window_send_clear_resend(_, _)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_window_send_clear_all_resends(_)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_window_send_push(_, _)).WillByDefault(Return(0));
    ON_CALL(*this, thread_recv_apply_remote_path_ping_state(_, _, _)).WillByDefault(Return());
    ON_CALL(*this, thread_recv_authenticate_packet(_, _, _, _, _)).WillByDefault(Return(0));
    ON_CALL(*this, thread_recv_replay_packet(_, _, _)).WillByDefault(Return(0));
    ON_CALL(*this, thread_recv_check_src_addr(_, _)).WillByDefault(Return(0));
    ON_CALL(*this, thread_recv_disconnect_peer_all_paths(_, _)).WillByDefault(Return());
    ON_CALL(*this, thread_recv_disconnect_service_all_paths(_)).WillByDefault(Return());
    ON_CALL(*this, thread_recv_dispatch_packet(_, _, _, _, _, _)).WillByDefault(Return(0));
    ON_CALL(*this, thread_recv_fin_fire(_, _)).WillByDefault(Return());
    ON_CALL(*this, thread_recv_fin_on_ack(_, _)).WillByDefault(Return());
    ON_CALL(*this, thread_recv_fin_on_packet(_, _, _)).WillByDefault(Return(THREAD_RECV_FIN_IGNORED));
    ON_CALL(*this, thread_recv_fin_pending_reached(_, _)).WillByDefault(Return(0));
    ON_CALL(*this, thread_recv_session_adopt(_, _)).WillByDefault(Return(0));
    ON_CALL(*this, thread_recv_set_all_path_ping_states(_, _, _)).WillByDefault(Return(0));
    ON_CALL(*this, thread_recv_set_path_ping_state(_, _)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_flow_control_resolve(_, _, _, _, _)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_flow_control_start(_)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_flow_control_stop(_)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_flow_control_trace_resource_ops(_)).WillByDefault(Return(nullptr));
    ON_CALL(*this, potr_internal_flow_control_sync_trace_resource(_, _)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_flow_control_sync_trace(_)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_flow_control_admit(_, _, _, _, _)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_flow_control_release(_, _, _)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_flow_control_on_received(_, _, _, _, _, _, _)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_flow_control_tick(_, _)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_flow_control_on_peer_freed(_, _)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_flow_control_refused(_, _, _, _)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_flow_control_on_packet(_, _, _)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_flow_control_send_query(_, _)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_flow_control_on_peer_packet(_, _, _)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_flow_control_piggyback_limit(_, _, _)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_flow_control_suppressed(_, _, _, _)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_flow_control_peer_state(_, _, _, _, _))
        .WillByDefault(
            [](potr_context *, potr_peer_id, cplat_monotonic_time, int *, uint32_t *allowance)
            {
                if (allowance != nullptr)
                {
                    *allowance = UINT32_MAX;
                }
                return 0;
            });
    ON_CALL(*this, potr_internal_flow_control_peer_mark_blocking(_, _, _)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_flow_control_note_queue_full(_, _)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_flow_control_collect_slow_peers_locked(_, _, _, _, _, _)).WillByDefault(Return(0U));
    ON_CALL(*this, potr_internal_flow_control_slow_peer_record_locked(_, _, _, _)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_flow_control_slow_peer_rejected_locked(_, _, _, _)).WillByDefault(Return(0));
    ON_CALL(*this, thread_recv_health_check_slow_peers(_, _))
        .WillByDefault(Return(potr_internal_optional_monotonic_time_none()));
    ON_CALL(*this, potr_internal_packet_build_flow_control(_, _, _, _, _, _, _, _)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_flow_control_report_limit(_, _, _)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_send_queue_check_space(_, _)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_send_queue_wait_flow(_, _, _)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_send_queue_wake_flow(_)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_send_queue_request_resend(_)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_send_queue_take_resend(_)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_send_queue_finish_resend(_)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_send_queue_get_failure(_)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_send_queue_measure_packet(_, _, _, _, _)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_send_queue_defer(_)).WillByDefault(Return(0U));
    ON_CALL(*this, potr_internal_send_queue_complete_deferred(_, _, _)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_receiver_flow_suppressed(_, _, _, _, _, _)).WillByDefault(Return(0));
    ON_CALL(*this, thread_recv_slot_deliver_payload_elem(_, _)).WillByDefault(Return());
    ON_CALL(*this, thread_recv_slot_init_ctx(_, _)).WillByDefault(Return());
    ON_CALL(*this, thread_recv_slot_init_peer(_, _, _)).WillByDefault(Return());
    ON_CALL(*this, thread_recv_sync_path_state(_)).WillByDefault(Return());
    ON_CALL(*this, thread_recv_wake_udp_interrupt_ping(_, _)).WillByDefault(Return());
    ON_CALL(*this, thread_recv_window_check_reorder_timeout(_)).WillByDefault(Return());
    ON_CALL(*this, thread_recv_window_check_resend_timeout(_)).WillByDefault(Return(0));
    ON_CALL(*this, thread_recv_window_release_held(_)).WillByDefault(Return());
    ON_CALL(*this, thread_recv_window_on_nack(_, _)).WillByDefault(Return());

    ON_CALL(*this, potr_internal_trace_socket_failure_at(_, _, _, _, _)).WillByDefault(Return());

    // auth
    ON_CALL(*this, potr_internal_auth_credentials_create(_, _, _)).WillByDefault(Return(POTR_OK));
    ON_CALL(*this, potr_internal_auth_credentials_dispose(_)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_auth_credentials_measure_certificate_list(_, _, _)).WillByDefault(Return(POTR_OK));
    ON_CALL(*this, potr_internal_auth_session_create(_, _, _, _)).WillByDefault(Return(POTR_OK));
    ON_CALL(*this, potr_internal_auth_session_dispose(_)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_auth_session_receive(_, _, _, _)).WillByDefault(Return(POTR_OK));
    ON_CALL(*this, potr_internal_auth_session_take_output(_, _, _, _)).WillByDefault(Return(POTR_OK));
    ON_CALL(*this, potr_internal_auth_session_get_timeout(_, _, _)).WillByDefault(Return(POTR_OK));
    ON_CALL(*this, potr_internal_auth_session_handle_timeout(_, _)).WillByDefault(Return(POTR_OK));
    ON_CALL(*this, potr_internal_auth_session_export_keys(_, _, _, _, _)).WillByDefault(Return(POTR_OK));
    ON_CALL(*this, potr_internal_auth_session_failure_reason(_)).WillByDefault(Return(""));

    // 公開関数は既定で実関数へ委譲する。
    ON_CALL(*this, potr_service_open_from_config(_, _, _, _, _, _, _, _, _, _))
        .WillByDefault(delegate_real_potr_service_open_from_config);
    ON_CALL(*this, potr_service_get_type(_, _, _))
        .WillByDefault(delegate_real_potr_service_get_type);
    ON_CALL(*this, potr_service_send(_, _, _, _, _, _)).WillByDefault(delegate_real_potr_service_send);
    ON_CALL(*this, potr_service_close(_)).WillByDefault(delegate_real_potr_service_close);
    ON_CALL(*this, potr_member_id_resolve_from_config(_, _, _))
        .WillByDefault(delegate_real_potr_member_id_resolve_from_config);
    ON_CALL(*this, potr_peer_find_by_member(_, _, _)).WillByDefault(delegate_real_potr_peer_find_by_member);
    ON_CALL(*this, potr_peer_get_info(_, _, _)).WillByDefault(delegate_real_potr_peer_get_info);
    ON_CALL(*this, potr_peer_connect(_, _)).WillByDefault(delegate_real_potr_peer_connect);
    ON_CALL(*this, potr_service_block(_, _, _)).WillByDefault(delegate_real_potr_service_block);
    ON_CALL(*this, potr_service_unblock(_, _, _)).WillByDefault(delegate_real_potr_service_unblock);
    ON_CALL(*this, potr_service_get_blocks(_, _, _, _)).WillByDefault(delegate_real_potr_service_get_blocks);
    ON_CALL(*this, potr_service_renew_group_key(_)).WillByDefault(delegate_real_potr_service_renew_group_key);

    // GROUP (Phase 3)
    ON_CALL(*this, potr_internal_certificate_key_for_peer(_, _, _, _)).WillByDefault(Return(POTR_ERR_DISCONNECTED));
    ON_CALL(*this, potr_internal_packet_seal_for_group_peer(_, _, _, _, _)).WillByDefault(Return(POTR_OK));
    ON_CALL(*this, potr_internal_send_queue_push_wait_epoch(_, _, _, _, _, _, _)).WillByDefault(Return(POTR_OK));
    ON_CALL(*this, potr_internal_send_queue_push_epoch(_, _, _, _, _, _)).WillByDefault(Return(POTR_OK));
    ON_CALL(*this, potr_internal_peer_create_group_fixed(_, _)).WillByDefault(Return(nullptr));
    ON_CALL(*this, potr_internal_peer_create_group_range(_, _, _, _, _)).WillByDefault(Return(nullptr));
    ON_CALL(*this, potr_internal_peer_ensure_recv_state(_, _)).WillByDefault(Return(POTR_OK));
    ON_CALL(*this, potr_internal_peer_rebase_recv_window(_, _)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_peer_release_recv_state(_)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_recv_release_held(_, _)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_peer_find_group_fixed(_, _)).WillByDefault(Return(nullptr));
    ON_CALL(*this, potr_internal_peer_find_group_by_session(_, _, _, _)).WillByDefault(Return(nullptr));
    ON_CALL(*this, potr_internal_peer_find_group_range_by_learned_addr(_, _, _, _)).WillByDefault(Return(nullptr));
    ON_CALL(*this, potr_internal_group_check_released_session(_, _, _, _, _, _, _)).WillByDefault(Return(0));
    ON_CALL(*this, potr_internal_group_record_released_session(_, _, _, _, _, _, _)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_group_mark_fixed_released(_, _, _, _)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_group_send_fin_to_peer(_, _)).WillByDefault(Return());
    ON_CALL(*this, potr_internal_group_released_deadline(_, _)).WillByDefault(Return(cplat_monotonic_time{0, 0}));
    ON_CALL(*this, potr_internal_auth_session_set_expected_peer_name(_, _)).WillByDefault(Return(POTR_OK));
    ON_CALL(*this, api_open_paths_unicast_raw_group(_)).WillByDefault(Return(POTR_OK));
    ON_CALL(*this, api_group_retry_unbound_paths(_, _)).WillByDefault(Return(POTR_OK));
    ON_CALL(*this, thread_recv_update_path_health(_, _)).WillByDefault(Return(0));
    ON_CALL(*this, thread_recv_window_accept_outer(_, _, _)).WillByDefault(Return(0));
    ON_CALL(*this, thread_recv_window_scan_ping_gap(_, _, _)).WillByDefault(Return());

    TESTFW_REGISTER_MOCK_INSTANCE(_mock_porter);
}

Mock_porter::~Mock_porter()
{
    TESTFW_UNREGISTER_MOCK_INSTANCE(_mock_porter);
}
