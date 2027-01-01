<!-- SPDX-License-Identifier: MPL-2.0 -->
# Kept behaviour

What a driver relies on, and the test that fails when it breaks. Every regression a
driver met gets a row with its fix, and so does every new feature that others can break
(input, sound, focus, screen). `tests/test_release_gates.py` fails when a row's test is
gone; the last release's own tests run against every change (docs/manager-release.md,
"Gates").

| What a driver does | Broke in | Test |
| --- | --- | --- |
| Opens App Manager on an NBT whose WalControl prints its window table | 0.50.2 to 0.60.3 | `tests/test_car_screen.py: test_the_log_is_not_needed` |
| Uses the menu while the unit is busy: a worker 4 s late does not close it | up to 0.60.3 | `tests/test_manager_gui.py: test_a_worker_held_up_for_four_seconds_keeps_the_menu` |
| Updates to a release whose worker hangs: it is not kept, the one before comes back | 0.59.2 to 0.60.5 | `tests/test_manager_stage.py: test_candidate_whose_worker_hangs_is_not_confirmed` |
| Gets the menu back within seconds of a worker that hangs, not after six more | 0.60.4, 0.60.5 | `tests/test_manager_stage.py: test_a_menu_whose_worker_hangs_is_back_soon_after_giving_it_up` |
| Has the plugin back after one start without it, on a full disk too (NBT EVO) | 0.58.0 to 0.60.5 | `tests/test_start_guard.cpp: testFiles` |
| Gets the menu back by itself after it lost its worker | up to 0.60.3 | `tests/test_manager_stage.py: test_a_menu_that_lost_its_worker_comes_back_by_itself` |
| Changes the volume of a guidance prompt over an application's sound | 0.31.3 to 0.55.1 | `tests/test_capture.cpp: test_table_told_guidance` |
| Installs an older version of an application | 0.20.2 to 0.54.3 | `tests/test_transaction.py: test_an_older_version_from_the_phone_is_reviewed_and_installed` |
| Presses Open after installing | 0.46.0 to 0.47.1 | `tests/test_ui.cpp: test_open_after_install` |
| Clears fault codes while parked | until 0.40.3 | `tests/test_app_host.py: test_bridge_19_diag_control_waits_for_parked_unless_drive` |
| Uses the menu on an NBT without it flickering | 0.50.1 | `tests/test_car_screen.py: test_idrive_renumbering_moves_the_menu_without_hiding_it` |
| Runs the display test without upsetting the display | 0.55.4, 0.56.0 | `tests/test_display_probe.py: test_a_lock_only_config_never_gets_a_window`, `tests/test_display_probe.py: test_nothing_is_shown_when_no_swap_is_accepted` |
| Opens App Manager on an NBT whose lockable display config has no client API and keeps iDrive visible | 0.57.0 | `tests/test_car_screen.py: test_lock_only_config_tries_gles_and_stays_headless_if_unavailable` |
| Keeps the NBT menu open and refreshes the window table after a video window is destroyed | | `tests/test_car_screen.py: test_destroyed_video_window_refreshes_the_open_menu` |
| Shows the NBT menu on a unit that keeps a hidden video window behind iDrive (NBT_M15392A), and leaves the screen to a camera shown in it | [installer #4](https://github.com/NBTFoundry/installer/issues/4) | `tests/test_car_screen.py: test_a_hidden_video_window_behind_idrive_leaves_the_menu_its_place`, `test_a_camera_behind_the_menu_is_uncovered_at_once` |
| Uses the NBT menu and applications after a USB video or reverse, with the video's hidden window behind iDrive | up to 0.60.8 | `tests/test_car_screen_faults.py: test_a_hidden_video_behind_idrive_leaves_the_menu_its_place` |
| Has the NBT menu back at the next start after its display failed once | up to 0.60.8 | `tests/test_car_screen.py: test_a_window_that_failed_once_is_opened_at_the_next_start` |
| Keeps iDrive's main menu after the setting of 0.47.0 | 0.47.0 | `tests/test_setup_refresh.py: test_main_menu_xml_of_0_47_0_goes_back_to_the_release` |
| Uses the manager when the unit stood still for seconds | until 0.55.0 | `tests/test_manager_stage.py: test_gui_heartbeat_loss_records_stage_and_fault_in_crash_report`, `tests/test_layer_manager.py: test_gui_keeps_its_heartbeat_while_layer_manager_is_slow` |
| Uses the manager while the head unit's disk takes seconds to answer: no restart, the knob is taken | until 0.60.6 | `tests/test_manager_gui.py: test_a_slow_disk_holds_up_neither_the_heartbeat_nor_the_knob`, `tests/test_manager_gui.py: test_a_worker_held_up_by_its_disk_for_ten_seconds_keeps_the_menu`, `tests/test_manager_gui.py: test_a_slow_disk_under_the_debug_log_does_not_hold_up_the_menu`, `tests/test_manager_gui.py: test_a_lock_that_waits_for_the_disk_does_not_hold_up_the_menu` |
| Opens the manager and applications while the disk holds their start up for seconds | up to 0.60.8 | `tests/test_held_up.py: test_a_menu_that_starts_slowly_opens`, `tests/test_app_host.py: test_an_application_that_starts_slowly_runs_and_counts_no_fault` |
| Opens the manager again on an NBT whose display call hung once, after it had been shown | 0.60.4 to 0.60.6 | `tests/test_car_screen.py: test_a_menu_shown_for_a_while_is_opened_again_after_a_call_that_hangs` |
| Uses the manager while LayerManager's tool is slow to end, or gives no answer | 0.53.0 to 0.57.1 | `tests/test_layer_manager.py: test_gui_keeps_its_heartbeat_while_a_tool_takes_4_s_to_end`, `tests/test_layer_manager.py: test_gui_stays_and_closes_while_every_tool_takes_4_s_to_end`, `tests/test_layer_manager.py: test_a_tool_that_never_ends_is_ended_and_the_gui_stays`, `tests/test_layer_manager.py: test_no_answer_about_its_window_does_not_take_the_manager_off_the_panel`, `tests/test_layer_manager.py: test_gui_opens_although_the_last_query_has_no_answer`, `tests/test_layer_manager.py: test_idrive_comes_back_although_the_query_has_no_answer` |
| Closes the manager; it is not started again | until 0.57.1 | `tests/test_manager_stage.py: test_worker_ending_before_the_gui_at_a_close_is_a_close`, `tests/test_manager_stage.py: test_worker_gone_under_a_gui_that_runs_on_is_the_workers_failure` |
| Touches an application; iDrive behind it hears nothing | until 0.55.0 | `tests/test_layer_manager.py: test_finger_on_an_app_without_touch_never_reaches_idrive` |
| Touches iDrive again after leaving an application | | `tests/test_layer_manager.py: test_idrive_has_its_touches_back_over_an_app_without_touch` |
| Presses MENU just as an application opens | until 0.55.2 | `tests/test_layer_manager.py: test_app_is_paused_when_menu_comes_as_it_gets_the_panel` |
| Presses OPTION with an application open | until 0.39 | `tests/test_capture.cpp: test_option_keep` |
| Presses BACK in the manager and in an application | | `tests/test_hmi_hold.cpp: test_back_is_held_and_exit_releases`, `tests/test_capture.cpp: test_back_keep` |
| Presses MENU, MEDIA or another button of iDrive: iDrive comes up | | `tests/test_hmi_hold.cpp: test_hard_key_steps_aside`, `tests/test_capture.cpp: test_key_for_idrive` |
| Reverses, then has the application back | until 0.35 | `tests/test_app_return.cpp: test_reverse`, `tests/test_app_return.cpp: test_late_camera` |
| Reverses a while after an application left the screen, then has it back | 0.60.3, 0.60.4 | `tests/test_app_return.cpp: test_late_reverse_over_our_empty_screen` |
| Opens the manager or an application while iDrive answers slowly: it stays open | 0.60.2 to 0.60.5 | `tests/test_plugin_hold.cpp: testLateAnswer`, `tests/test_hmi_hold.cpp: test_own_popup` |
| Has the application back as reverse, park assist or a call ends, a key pressed around it or not | 0.60.3 to 0.60.5 | `tests/test_plugin_hold.cpp: testReturnAfterReverse`, `tests/test_app_return.cpp: test_late_reverse_over_our_empty_screen` |
| Sees the gamepad test's stick dots move the way the sticks do | until 0.60.4 | `tests/test_ui.cpp: test_gamepad_dots` |
| Takes a call, then has the application back | until 0.35 | `tests/test_app_return.cpp: test_call_after_the_screen` |
| Has an application back after a call or the reverse camera on NBT, wherever its frame was | until 0.57.4 | `tests/test_display_deadline.cpp: test_a_pause_is_not_the_frames_time` |
| Accepts or ends a call with the knob, moves a camera view with it, then has the application back | 0.55.0 to 0.57.1 | `tests/test_capture_shim.py: test_a_call_handled_with_the_controller_brings_the_application_back`, `tests/test_app_return.cpp: test_call_handled_with_the_knob`, `tests/test_app_return.cpp: test_push_just_before_a_call`, `tests/test_app_return.cpp: test_camera_with_a_tilt` |
| Opens an application again at the moment it is set aside for iDrive | until 0.57.4 | `tests/test_app_host.py: test_a_show_asked_while_it_is_being_paused_is_not_lost` |
| Has the menu and the application on an NBT while another program asks for its windows | until 0.57.4 | `tests/test_car_screen.py: test_two_programs_asking_at_once_are_told_apart`, `tests/test_car_screen.py: test_the_menu_is_shown_while_another_program_asks` |
| Presses MENU or NAV during a call and stays in iDrive | | `tests/test_app_return.cpp: test_menu_during_a_call`, `tests/test_capture.cpp: test_native_key_class` |
| Presses a number key for the screen iDrive is on already (CarPlay) in an application opened over it: iDrive shows | 0.57.0, 0.57.1 | `tests/test_hmi_hold.cpp: test_phone_show_number_key`, `tests/test_capture.cpp: test_number_keys` |
| Touches an application after iDrive took its focus for a moment | until 0.57.1 | `tests/test_layer_manager.py: test_shown_app_has_its_touch_back_after_a_pause` |
| Goes to iDrive on purpose and stays there | | `tests/test_app_return.cpp: test_driver_choice` |
| Has the navigation hint of an application back after a pause | | `tests/test_app_host.py: test_display_guidance_returns_after_a_pause` |
| Sees the volume bar over the manager and an application | | `tests/test_layer_manager.py: test_volume_osd_overlays_manager_and_app_and_auto_clears`, `tests/test_car_screen.py: test_the_volume_bar_is_drawn_over_the_menu` |
| Holds BACK to leave an application that hangs | | `tests/test_layer_manager.py: test_gui_forced_escape_on_held_back_stops_hung_app` |
| Opens the manager while a phone, a cable or neither is there | | `tests/test_phone_usb_lifecycle.py: test_unavailable_usb_does_not_block_manager`, `tests/test_ui.cpp: test_idle_usb_does_not_block_menu` |
| Opens the manager from the phone and with a shortcut button | | `tests/test_hmi_hold.cpp: test_phone_open`, `tests/test_shortcut.py: test_a_press_opens_the_manager_or_brings_the_application_back` |
| Closes an NBT's menu with BACK or MENU | | `tests/test_car_screen.py: test_back_closes_a_manager_shown_with_no_window`, `tests/test_car_screen.py: test_menu_closes_a_manager_shown_with_no_window` |
| Updates everything at once from the phone | | `tests/test_transaction.py: test_an_update_batch_is_reviewed_once_as_a_list` |
| Updates with a small file; when the car cannot use it, the full one installs in its place | | `tests/test_patch.py: test_a_patch_the_car_cannot_use_is_answered_with_a_request_for_the_full_package`, `tests/test_patch.py: test_update_all_goes_on_after_a_patch_that_did_not_fit`, `tests/test_phone_manager_update.py: test_a_patch_the_car_cannot_use_asks_for_the_full_release` |
| Keeps the installed version, its files and icon when power goes during an update with a small file | | `tests/test_patch.py: test_every_interrupted_step_restores_the_previous_version` |
| Updates the manager; a bad update goes back by itself | | `tests/test_manager_stage.py: test_signed_initial_update_and_rollback` |
| Removes an application and nothing else | | `tests/test_app_provision.py: test_uninstall_removes_everything_of_the_application_only` |
| Opens the manager whatever an application left on the car (a 17th application, a broken profile or record), and updates it | 0.46.0 to 0.47.1 | `tests/test_bad_state.py: test_more_applications_than_the_list_holds`, `tests/test_bad_state.py: test_a_profile_that_is_a_symbolic_link`, `tests/test_bad_state.py: test_installed_records_that_cannot_be_read`, `tests/test_bad_state.py: test_an_interrupted_update_left_behind` |
| Opens the manager when phones cannot be served or the disk is full | | `tests/test_bad_state.py: test_a_phones_folder_others_may_write`, `tests/test_bad_state.py: test_a_restart_count_that_cannot_be_cleared` |
| Keeps the manager open when the worker answers something the menu cannot read | 0.46.0 to 0.47.1 | `tests/test_manager_gui.py: test_gui_keeps_a_worker_whose_answer_it_cannot_read`, `tests/test_session.cpp: test_a_failed_command_is_answered_and_the_worker_goes_on` |
| Sends a crash report that names the request that closed the menu, and why | until 0.59.3 | `tests/test_manager_gui.py: test_the_crash_report_names_the_request_that_closed_the_menu`, `tests/test_transaction.py: test_the_channel_names_the_request_that_closed_it_and_why` |
| Closes the manager without a crash report | | `tests/test_bad_state.py: test_the_gui_closing_its_channel_is_no_failure` |
| Uses the number keys as a game's controls | | `tests/test_controller_feed.cpp`, `tests/test_capture_shim.py: test_active_shim_suppresses_expires_and_escapes` |
| Chooses Wi-Fi on Add phone when the car's Wi-Fi does not start: told so, and what to do | 0.29.0 to 0.57.1 | `tests/test_ui.cpp: test_wifi_pairing_failure_is_said`, `tests/test_ui.cpp: test_add_phone_refusals_change_the_screen` |
| Reads an error shown after an install: it stays until OK | 0.44.0 to 0.57.1 | `tests/test_ui.cpp: test_error_result_after_an_install_stays` |
| Stops an application after a phone's package was rejected: no "Cannot stop" | 0.54.1 to 0.57.1 | `tests/test_ui.cpp: test_stop_after_a_rejected_package` |
| Pairs over Wi-Fi with a car whose Wi-Fi name is not plain ASCII | until 0.57.1 | `tests/test_ui.cpp: test_wifi_name_beyond_ascii` |
| Sees on Add phone that a unit has no USB pairing | | `tests/test_ui.cpp: test_pairing_connection_mode` |
| Keeps the menu on a head unit that stood still for seconds: no restart, no crash report | until 0.57.1 | `tests/test_transaction.py: test_a_unit_that_stood_still_is_not_a_silent_worker` |
| Opens the manager although an interrupted change left something in the next activation record's place | until 0.57.2 | `tests/test_manager_store.py: test_a_leftover_next_record_does_not_keep_the_manager_closed` |
| Is told on the car screen when more applications are installed than the list shows | | `tests/test_ui.cpp: test_hidden_applications`, `tests/test_app_provision.py: test_more_applications_than_are_listed` |
| Has an iDrive that starts, whatever the manager's plugin does to it: off after three crashes, never after short trips, on again with an update | until 0.57.4 | `tests/test_start_guard.cpp: testCrashes`, `tests/test_start_guard.cpp: testShortTrips`, `tests/test_plugin_life.cpp: testGuard`, `tests/test_setup_refresh.py: test_a_plugin_off_after_crashes_works_again_once_updated` |
| Uses an application that holds iDrive (Android Auto) after getting back in the car, with iDrive's welcome screen or a popup on top | until 0.60.0 | `tests/test_hmi_hold.cpp: test_application_input_with_its_picture`, `tests/test_hmi_hold.cpp: test_application_hold_unanswered`, `tests/test_hmi_hold.cpp: test_hold_past_a_popup`, `tests/test_hmi_hold.cpp: test_own_popup`, `tests/test_hmi_hold.cpp: test_left_over`, `tests/test_capture.cpp: test_knob_of_a_message`, `tests/test_capture_shim.py: test_active_shim_suppresses_expires_and_escapes` |
| Keeps the menu while the display's tool takes seconds to start | until 0.60.7 | `tests/test_held_up.py: test_a_display_tool_that_starts_late_does_not_end_the_menu` |
| Opens the manager on a full disk although an update waits for its trial; the update is tried again | until 0.60.7 | `tests/test_held_up.py: test_a_full_disk_does_not_keep_the_manager_away_before_a_trial` |
| Has the release before back soon when a new one's worker hangs | until 0.60.7 | `tests/test_held_up.py: test_an_update_whose_worker_keeps_hanging_goes_back_after_two_starts` |
| Sees the camera although the menu stands still (NBT) | until 0.60.7 | `tests/test_car_screen_faults.py: test_a_camera_while_the_menu_stands_still_is_not_covered` |
| Has the menu back after a display call that hung (NBT) | until 0.60.7 | `tests/test_car_screen_faults.py: test_a_menu_stuck_in_the_display_comes_back_by_itself` |
| Has the menu after one start, or one close, cut short (NBT) | until 0.60.7 | `tests/test_car_screen_faults.py: test_a_start_cut_short_once_is_tried_again_and_twice_is_not`, `tests/test_car_screen_faults.py: test_a_close_that_hangs_does_not_keep_the_menu_away` |
