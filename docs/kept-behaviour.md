<!-- SPDX-License-Identifier: MPL-2.0 -->
# Kept behaviour

What a driver relies on, and the test that fails when it breaks. Every regression a
driver met gets a row with its fix, and so does every new feature that others can break
(input, sound, focus, screen). `tests/test_release_gates.py` fails when a row's test is
gone; the last release's own tests run against every change (docs/manager-release.md,
"Gates").

| What a driver does | Broke in | Test |
| --- | --- | --- |
| Changes the volume of a guidance prompt over an application's sound | 0.31.3 to 0.55.1 | `tests/test_capture.cpp: test_table_told_guidance` |
| Installs an older version of an application | 0.20.2 to 0.54.3 | `tests/test_transaction.py: test_an_older_version_from_the_phone_is_reviewed_and_installed` |
| Presses Open after installing | 0.46.0 to 0.47.1 | `tests/test_ui.cpp: test_open_after_install` |
| Clears fault codes while parked | until 0.40.3 | `tests/test_app_host.py: test_bridge_19_diag_control_waits_for_parked_unless_drive` |
| Uses the menu on an NBT without it flickering | 0.50.1 | `tests/test_car_screen.py: test_idrive_renumbering_moves_the_menu_without_hiding_it` |
| Runs the display test without upsetting the display | 0.55.4, 0.56.0 | `tests/test_display_probe.py: test_a_lock_only_config_never_gets_a_window`, `tests/test_display_probe.py: test_nothing_is_shown_when_no_swap_is_accepted` |
| Opens App Manager on an NBT whose lockable display config has no client API and keeps iDrive visible | 0.57.0 | `tests/test_car_screen.py: test_lock_only_config_tries_gles_and_stays_headless_if_unavailable` |
| Keeps iDrive's main menu after the setting of 0.47.0 | 0.47.0 | `tests/test_setup_refresh.py: test_main_menu_xml_of_0_47_0_goes_back_to_the_release` |
| Uses the manager when the unit stood still for seconds | until 0.55.0 | `tests/test_manager_stage.py: test_gui_heartbeat_loss_records_stage_and_fault_in_crash_report`, `tests/test_layer_manager.py: test_gui_keeps_its_heartbeat_while_layer_manager_is_slow` |
| Touches an application; iDrive behind it hears nothing | until 0.55.0 | `tests/test_layer_manager.py: test_finger_on_an_app_without_touch_never_reaches_idrive` |
| Touches iDrive again after leaving an application | | `tests/test_layer_manager.py: test_idrive_has_its_touches_back_over_an_app_without_touch` |
| Presses MENU just as an application opens | until 0.55.2 | `tests/test_layer_manager.py: test_app_is_paused_when_menu_comes_as_it_gets_the_panel` |
| Presses OPTION with an application open | until 0.39 | `tests/test_capture.cpp: test_option_keep` |
| Presses BACK in the manager and in an application | | `tests/test_hmi_hold.cpp: test_back_is_held_and_exit_releases`, `tests/test_capture.cpp: test_back_keep` |
| Presses MENU, MEDIA or another button of iDrive: iDrive comes up | | `tests/test_hmi_hold.cpp: test_hard_key_steps_aside`, `tests/test_capture.cpp: test_key_for_idrive` |
| Reverses, then has the application back | until 0.35 | `tests/test_app_return.cpp: test_reverse`, `tests/test_app_return.cpp: test_late_camera` |
| Takes a call, then has the application back | until 0.35 | `tests/test_app_return.cpp: test_call_after_the_screen` |
| Goes to iDrive on purpose and stays there | | `tests/test_app_return.cpp: test_driver_choice` |
| Has the navigation hint of an application back after a pause | | `tests/test_app_host.py: test_display_guidance_returns_after_a_pause` |
| Sends a picture to the selected G30 display or J29 cluster in Park and Drive | | `tests/kombi_display.cpp: sharedDisplayTests`, `tests/kombi_native.cpp: driving` |
| Changes PiP destination without cancelling the new owner | | `tests/kombi_session.cpp: selectionChanged` |
| Gets RPM and gear back after an interrupted picture stop | | `tests/kombi_session.cpp: interruptedEnd`, `tests/kombi_session.cpp: revokedEnd` |
| Gets the display back when navigation reports idle | | `tests/kombi_native.cpp: navigationFormats`, `tests/kombi_display.cpp: driving` |
| Streams a complete HUD frame and stops the application | | `tests/kombi_display.cpp: videoSlot` |
| Shows full-colour frames on a 6WB in Park and Drive | | `tests/kombi_display.cpp: bitmapColour`, `tests/kombi_native.cpp: driving` |
| Sees the volume bar over the manager and an application | | `tests/test_layer_manager.py: test_volume_osd_overlays_manager_and_app_and_auto_clears`, `tests/test_car_screen.py: test_the_volume_bar_is_drawn_over_the_menu` |
| Holds BACK to leave an application that hangs | | `tests/test_layer_manager.py: test_gui_forced_escape_on_held_back_stops_hung_app` |
| Opens the manager while a phone, a cable or neither is there | | `tests/test_phone_usb_lifecycle.py: test_unavailable_usb_does_not_block_manager`, `tests/test_ui.cpp: test_idle_usb_does_not_block_menu` |
| Opens the manager from the phone and with a shortcut button | | `tests/test_hmi_hold.cpp: test_phone_open`, `tests/test_shortcut.py: test_a_press_opens_the_manager_or_brings_the_application_back` |
| Closes an NBT's menu with BACK or MENU | | `tests/test_car_screen.py: test_back_closes_a_manager_shown_with_no_window`, `tests/test_car_screen.py: test_menu_closes_a_manager_shown_with_no_window` |
| Updates everything at once from the phone | | `tests/test_transaction.py: test_an_update_batch_is_reviewed_once_as_a_list` |
| Updates the manager; a bad update goes back by itself | | `tests/test_manager_stage.py: test_signed_initial_update_and_rollback` |
| Removes an application and nothing else | | `tests/test_app_provision.py: test_uninstall_removes_everything_of_the_application_only` |
| Uses the number keys as a game's controls | | `tests/test_controller_feed.cpp`, `tests/test_capture_shim.py: test_active_shim_suppresses_expires_and_escapes` |
