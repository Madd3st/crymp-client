"""Tiny in-memory traces and temporary archives; no engine or real match data."""
import json
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "Tools/OfflineCheck"))
import approach_report as report

W = "[WarsBots] "


def line(t, text):
    return f"{t:.2f} {W}{text}\n"


def order(t, actor, team=1, target=7, role="capture", reason="start"):
    return line(t, f"PS ORDER team={team} bot={actor} target={target} role={role} pair=1 reason={reason}")


def move(t, actor, x, hp=100):
    return line(t, f"MOVE TRACE actor={actor} kind=bot pos=({x},0,0) health={hp} speed=1")


def owner(t, previous, team):
    return line(t, f"PS OWNER target=7 previous={previous} owner={team}")


def rally(t, actor, state, target=7, waited=0):
    return line(t, f"PAIR RALLY actor={actor} target={target} state={state} waited={waited}")


def base():
    return [line(0, "PS CAPTURE dest id=7 pos=(100,0,0)"),
            line(0, "PS CAPTURE dest id=8 pos=(900,0,0)"), owner(0, -1, 2),
            order(1, 1), order(1, 2, 2, role="hold"), move(1, 2, 105)]


def analyze(trace):
    data, waits = report.read_trace(iter(trace))
    return report.analyze(data, waits)


class ApproachTests(unittest.TestCase):
    def test_solo_first_30m_only_and_capture(self):
        trace = base() + [move(1, 1, 69), move(1.25, 1, 70), move(1.5, 1, 75),
                          owner(1.75, 2, 1), order(1.75, 1, role="hold"), move(2, 1, 100)]
        r = analyze(trace)
        self.assertEqual(len(r["approaches"]), 1)
        a = r["approaches"][0]
        self.assertEqual((a["t"], a["allies"], a["enemies"], a["outcome"]), (1.25, 0, 0, "taken"))
        # Defender is 35m away at first approach: deliberately outside NEAR_METRES.
        # A mutation of the 30m approach definition must change this exact timestamp.
        self.assertEqual(r["captures"], 1)
        self.assertEqual(r["captures_hour"], 3600)

    def test_pair_death_and_no_capture_after_death(self):
        trace = base() + [order(1, 3), move(1, 3, 80), move(1.1, 2, 100),
                          move(1.2, 1, 75), order(1.3, 1, reason="same"), move(1.4, 1, 80),
                          line(1.5, "#1 death observed EntityId=1 health=0"),
                          owner(1.6, 2, 1), move(2, 2, 100)]
        r = analyze(trace)
        a = next(a for a in r["approaches"] if a["actor"] == 1)
        self.assertEqual((a["allies"], a["enemies"], a["outcome"]), (1, 1, "death"))
        self.assertEqual(r["cohorts"]["one_enemy"]["together"]["died_pct"], 100)

    def test_switch_ends_attempt_before_later_capture(self):
        trace = base() + [move(1.1, 1, 80), order(1.2, 1, target=8, reason="rebalance"),
                          owner(1.3, 2, 1), move(2, 2, 100)]
        a = analyze(trace)["approaches"][0]
        self.assertEqual(a["outcome"], "reassigned")

    def test_health_death_same_tick_ordering_and_respawn(self):
        trace = base() + [move(1.1, 1, 80), move(1.2, 1, 80, hp=0), owner(1.2, 2, 1),
                          line(1.3, "#1 death observed EntityId=1 health=0"),
                          owner(2, 1, 2), order(2, 1, reason="respawn"),
                          line(2, "PS REVIVE SEEN EntityId=1"), move(2.1, 1, 80), move(2.5, 2, 100)]
        aa = [a for a in analyze(trace)["approaches"] if a["actor"] == 1]
        self.assertEqual([a["outcome"] for a in aa], ["death", "open"])
        self.assertNotEqual(aa[0]["life"], aa[1]["life"])

    def test_no_future_or_stale_or_dead_support(self):
        trace = base()[:-1] + [move(1, 2, 200), order(1, 3), move(1, 3, 80), move(1.2, 1, 80),
                          move(1.21, 2, 80), line(1.3, "#3 death observed EntityId=3 health=0"),
                          order(1.4, 1, target=8), order(2.5, 1, target=7), move(2.6, 1, 80)]
        aa = [a for a in analyze(trace)["approaches"] if a["actor"] == 1]
        self.assertEqual((aa[0]["allies"], aa[0]["enemies"]), (1, 0))
        self.assertEqual((aa[1]["allies"], aa[1]["enemies"]), (0, 0))

    def test_gap_censors_before_later_capture(self):
        r = analyze(base() + [move(1.1, 1, 80), move(3, 1, 80), owner(3.1, 2, 1)])
        self.assertEqual(r["approaches"][0]["outcome"], "gap")

    def test_neutral_separate_and_no_reentry_or_friendly_approach(self):
        trace = base() + [owner(1, 2, 0), move(1.1, 1, 80), move(1.2, 1, 60),
                          move(1.3, 1, 80), owner(1.4, 0, 1)]
        r = analyze(trace)
        self.assertEqual(r["cohorts"]["enemy"]["all"]["n"], 0)
        self.assertEqual(r["cohorts"]["nonfriendly_enemy"]["all"]["n"], 1)
        self.assertEqual(len(r["approaches"]), 1)
        self.assertEqual(len(analyze(base() + [owner(1, 2, 1), move(1.1, 1, 80)])["approaches"]), 0)

    def test_rally_logged_ends_death_switch_and_open(self):
        trace = base() + [rally(1.1, 1, "wait"), rally(1.6, 1, "joined", waited=.5),
                          rally(1.7, 1, "wait"), rally(2.2, 1, "stopped", waited=.5),
                          rally(2.3, 1, "wait"), rally(2.8, 1, "gone", waited=.5),
                          rally(2.9, 1, "wait"), line(3, "#1 death observed EntityId=1 health=0"),
                          order(3.1, 1, reason="respawn"), rally(3.2, 1, "wait"),
                          order(3.3, 1, target=8), rally(3.4, 1, "wait", target=8), move(4, 2, 105)]
        w = analyze(trace)["waits"]
        self.assertEqual(w["outcomes"], dict(joined=1, stopped=1, gone=1, death=1, switch=1, open=1))
        self.assertEqual(w["count"], 6)
        self.assertEqual(w["dead_waiters"], 1)
        self.assertAlmostEqual(w["seconds_total"], 2.3)

    def test_warmup_and_next_level_excluded(self):
        trace = base() + [move(1.1, 1, 80), line(31, "Match participant removed EntityId=1"),
                          order(31.5, 1, reason="respawn"), move(32, 1, 80),
                          move(700, 1, 80), line(1, "new level"), owner(2, 2, 1)]
        r = analyze(trace)
        self.assertEqual(r["window"], [31, 700])
        self.assertEqual(len(r["approaches"]), 1)
        self.assertEqual(r["captures"], 0)

    def test_wait_deaths_in_different_matches_are_not_deduplicated(self):
        r = analyze(base() + [rally(1.1, 1, "wait"), line(1.5, "#1 death observed EntityId=1 health=0")])
        r["result"] = dict(native="test")
        self.assertEqual(report.aggregate([r, r])["waits"]["dead_waiters"], 2)

    def test_terminal_marker_after_switch_is_not_a_second_wait(self):
        r = analyze(base() + [rally(1.1, 1, "wait"), order(1.2, 1, target=8),
                              rally(1.5, 1, "gone")])
        self.assertEqual(r["waits"]["outcomes"], dict(switch=1))
        self.assertEqual([e["state"] for e in r["unmatched_rally_ends"]], ["gone"])

    def test_archive_fallback_dedup_and_incomplete(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)/"series"
            run = folder/"run-01"
            logs = run/"Logs"
            logs.mkdir(parents=True)
            (folder/"match.json").write_text(json.dumps(dict(checkout="test", speed=8, settings={})))
            (logs/"server.log").write_text("no result\n")
            # Incomplete run is excluded before trying to open a trace.
            self.assertFalse(report.inspect(run)["included"])
            trace = run/"LocalAppData/WarsBots/Logs/server.bots.log"
            trace.parent.mkdir(parents=True)
            trace.write_text("".join(base()+[move(1.1, 1, 80), owner(1.2, 2, 1)]))
            (logs/"server.log").write_text(W+"PS RESULT winner=1 reason=1 hq1=5000 hq2=0\n")
            r = report.inspect(run)
            self.assertEqual(r["captures"], 1)
            self.assertEqual(r["trace"], str(trace))
            (logs/"server.bots.log").write_bytes(trace.read_bytes())
            r = report.inspect(run)
            self.assertEqual(len(r["unused_trace_copies"]), 1)
            self.assertEqual(len(report.find_runs([folder, run, folder])), 1)
            self.assertEqual(report.build_report([r])["groups"][0]["captures"], 1)


if __name__ == "__main__":
    unittest.main()
