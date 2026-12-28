"""The stdio bridge can be exercised without Qt, hardware or a real desktop."""
import json
import unittest
from unittest.mock import Mock, patch

from desktop.scope_mcp import Window, discover

PNG = "iVBORw0KGgo="  # PNG signature for the adapter's framing check


def state(**kwargs):
    result = dict(protocol=2, controls={}, busy=False, file="f.uba",
                  filter="", pid="*", addr=-1, ep=-1, hideSof=True, errorsOnly=False,
                  mode="raw", duration=60, follow=True, page=1, matches=10,
                  seq="456", row=1, agentOwned=False)
    result.update(kwargs)
    return result


def observation(**kwargs):
    return state(commands=["filter", "stop", "row"], png=PNG, **kwargs)


class ScopeMcpTest(unittest.TestCase):
    def setUp(self):
        self.send = Mock()
        self.window = Window(42, self.send)

    def observe(self, **kwargs):
        self.send.return_value = observation(**kwargs)
        return self.window.call("scope_observe", {})

    def step(self, op="filter", **kwargs):
        return self.window.call("scope_step", dict(op=op, **kwargs))

    def test_only_one_enabled_window_can_be_selected_implicitly(self):
        with patch("sys.platform", "win32"), patch("desktop.scope_channel.glob.glob") as pipes:
            for names in ([], ["UsbScope-UI-10", "UsbScope-UI-20"]):
                pipes.return_value = names
                with self.assertRaises(ValueError):
                    discover()
            pipes.return_value = ["UsbScope-UI-42", "UsbScope-UI-nonpid"]
            self.assertEqual(discover(), 42)

    def test_discovery_is_pinned_between_observation_and_step(self):
        finder = Mock(side_effect=[42, 99])
        window = Window(send=self.send, find=finder)
        self.send.side_effect = [observation(), state(checked=True, beforePng=PNG, afterPng=PNG),
                                 observation()]
        window.call("scope_observe", {})
        window.call("scope_step", {"op": "row", "value": "1"})
        window.call("scope_observe", {})
        self.assertEqual([args[0][0] for args in self.send.call_args_list], [42, 42, 99])

    def test_state_guard_expect_and_two_images(self):
        observed = self.observe()
        self.assertEqual([c["type"] for c in observed["content"]], ["text", "image"])
        self.send.return_value = state(checked=True, beforePng=PNG, afterPng=PNG,
                                       matches=4, filter="pid=IN")
        result = self.step(value="pid=IN", expect={"matches": 4})
        pid, request = self.send.call_args[0]
        self.assertEqual(pid, 42)
        self.assertEqual(request["guard"]["matches"], 10)
        self.assertEqual(request["guard"]["file"], "f.uba")
        self.assertEqual(request["expect"], {"matches": 4})
        self.assertTrue(request["frames"])
        self.assertFalse(result["isError"])
        self.assertEqual([c["type"] for c in result["content"]], ["text", "image", "image"])
        self.assertNotIn("afterPng", json.loads(result["content"][0]["text"]))
        self.send.return_value = state(checked=True, beforePng=PNG, afterPng=PNG)
        self.step("row", value="1")
        guard = self.send.call_args[0][1]["guard"]
        self.assertEqual(guard["matches"], 4)
        self.assertNotIn("follow", guard)

    def test_only_advertised_controls_on_observed_idle_gui(self):
        with self.assertRaises(ValueError):
            self.step()
        self.observe(animating=True)
        with self.assertRaises(ValueError):
            self.step()
        self.observe()
        with self.assertRaises(ValueError):
            self.step("shell")
        self.assertEqual(self.send.call_count, 2)

    def test_manual_capture_cannot_be_stopped(self):
        self.observe(busy=True)
        with self.assertRaises(ValueError):
            self.step("stop")
        self.assertEqual(self.send.call_count, 1)

    def test_live_guard_allows_counters_and_selection_to_progress(self):
        self.observe(busy=True, agentOwned=True)
        self.send.return_value = state(checked=True, beforePng=PNG, afterPng=PNG)
        self.step("stop")
        guard = self.send.call_args[0][1]["guard"]
        self.assertTrue(guard["busy"])
        self.assertFalse(set(guard) & {"seq", "row", "matches", "page"})

    def test_check_failure_preserves_evidence_and_requires_observation(self):
        self.observe()
        self.send.return_value = state(checked=False, beforePng=PNG, afterPng=PNG,
                                       error="stale file")
        result = self.step()
        self.assertTrue(result["isError"])
        self.assertEqual(len(result["content"]), 3)
        with self.assertRaises(ValueError):
            self.step()
        self.assertEqual(self.send.call_count, 2)

    def test_invalid_frames_protocol_or_missing_check_fail_closed(self):
        for bad in (dict(beforePng="YmFk"), dict(protocol=1), dict(checked=False)):
            self.observe()
            response = state(checked=True, beforePng=PNG, afterPng=PNG)
            response.update(bad)
            self.send.return_value = response
            with self.assertRaises(ValueError):
                self.step()
            self.assertIsNone(self.window.previous)

    def test_lost_window_invalidates_last_observation(self):
        self.observe()
        self.send.side_effect = OSError("disconnected")
        with self.assertRaises(OSError):
            self.step()
        with self.assertRaises(ValueError):
            self.step()
