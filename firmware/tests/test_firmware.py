import os
import subprocess
import tempfile
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
ARDUINO_JSON = ROOT / '.pio/libdeps/cyd/ArduinoJson/src'


class FirmwareTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        if not (ARDUINO_JSON / 'ArduinoJson.h').is_file():
            raise RuntimeError('Run pio run -e cyd to install the firmware dependencies first')
        temp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(temp.cleanup)
        stubs = Path(temp.name)
        shim = ROOT / 'tests/firmware_stubs.hpp'
        for name in ('Arduino.h', 'TFT_eSPI.h', 'Preferences.h', 'SPI.h',
                     'XPT2046_Touchscreen.h', 'esp_system.h'):
            (stubs / name).symlink_to(shim)
        cls.exe = stubs / 'firmware_host'
        subprocess.run([
            os.environ.get('CXX', 'c++'), '-std=c++17', '-I', stubs,
            '-I', ROOT / 'include', '-I', ARDUINO_JSON,
            ROOT / 'tests/firmware_host.cpp', '-o', cls.exe,
        ], cwd=stubs, check=True)

    def check_case(self, case):
        subprocess.run([self.exe, case], cwd=self.exe.parent, check=True, capture_output=False)

    def test_cpu_only_host_can_be_idle(self):
        self.check_case('missing_gpu')

    def test_long_inactivity_still_counts_as_sleep(self):
        self.check_case('long_idle')

    def test_touch_brightness_does_not_exceed_pwm_limits(self):
        self.check_case('brightness')

    def test_temperature_header_replaces_usb_indicator_on_all_pages(self):
        self.check_case('temperature_header')

    def test_settings_only_show_active_features_and_keep_touch_targets(self):
        self.check_case('settings_rows')

    def test_partial_system_refresh(self):
        self.check_case('partial_system')

    def test_partial_network_rescales_only_affected_columns(self):
        self.check_case('partial_network')

    def test_partial_process_refresh_erases_disappearing_rows(self):
        self.check_case('partial_processes')

    def test_short_home_music_stays_still_with_note_and_clears_on_disconnect(self):
        self.check_case('music_home')

    def test_home_load_shows_previous_peak_in_dim_color_and_expires_it(self):
        self.check_case('home_peak')

    def test_situational_dialogue_speaks_once_and_yields_to_heat(self):
        self.check_case('situational_dialogue')

    def test_mascot_easter_egg_can_be_triggered_by_tapping(self):
        self.check_case('mascot_easter_egg')

    def test_returning_to_the_same_status_alternates_the_pose(self):
        self.check_case('status_pose_variants')

    def test_auto_home_clears_the_previous_page_before_painting(self):
        self.check_case('review_auto_home')

    def test_os_dialogue_uses_current_host_and_recurs(self):
        self.check_case('host_os_dialogue')

    def test_logs_and_power_skip_unchanged_rows(self):
        self.check_case('static_logs_power')

    def test_home_does_not_paint_unchanged_telemetry(self):
        self.check_case('home_static_metrics')

    def test_home_disk_has_its_own_bottom_row_and_indicates_read_write_activity(self):
        self.check_case('home_disk_row')

    def test_ticker_measures_and_scrolls_cyrillic_by_screen_cells(self):
        self.check_case('cyrillic_ticker')

    def test_music_supports_double_width_ideographs_and_has_its_own_color(self):
        self.check_case('cjk_music')

    def test_navigation_wraps_from_settings_to_home(self):
        self.check_case('wrap_pages')

    def test_logs_keep_timestamps_and_lead_directly_to_power(self):
        self.check_case('logs_and_navigation')

    def test_mascot_touch_plays_once_without_screen_clear(self):
        self.check_case('mascot_touch')

    def test_v13_gesture_marks_update_even_when_the_face_stays_the_same(self):
        self.check_case('v13_gestures')

    def test_status_change_does_not_erase_temperature_between_hud_updates(self):
        self.check_case('status_keeps_temperature')

    def test_mascot_text_smoke_updates_without_a_face_or_screen_clear(self):
        self.check_case('mascot_smoke')

    def test_mascot_phrase_variety_context_and_keyword_colors(self):
        self.check_case('mascot_dialogue')

    def test_mascot_coffee_frames_and_overheat_priority(self):
        self.check_case('mascot_coffee')

    def test_mascot_sleep_and_wake_frames(self):
        self.check_case('mascot_sleep')

    def test_night_screen_only_updates_clock_in_header(self):
        self.check_case('night_without_clock')

    def test_header_time_updates_in_place_and_clears_when_offline(self):
        self.check_case('header_time')

    def test_coffee_steam_stays_above_cup_and_updates_separately(self):
        self.check_case('coffee_steam')

    def test_uart_buffer_set_before_start(self):
        self.check_case('uart_buffer')

    def test_bar_draws_contiguous_runs(self):
        self.check_case('bar_runs')

    def test_build_failure_dialogue_survives_first_home_redraw(self):
        self.check_case('boot_alert')

    def test_split_and_oversized_serial_frames(self):
        self.check_case('split_packets')
