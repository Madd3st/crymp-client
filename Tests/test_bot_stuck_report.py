"""Engine-free tests of audit identity, outcomes, censoring and accounting."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'Tools/OfflineCheck'))
import stuck_report as m


def move(t,actor=7,x=0,hp=100,speed=0,kind='bot',extra=''):
    return (f'{t:.3f} MOVE TRACE actor={actor} kind={kind} pos=({x},0,3) '
            f'speed={speed} health={hp} jump=0 land=0 jumpEdges=0 landEdges=0 {extra}')


def alarm(t,actor=7,x=0,corner=5):
    return (f'{t:.3f} #1 UNSTICK step=sprint pos=({x},0,3) corner=({corner},0,3) '
            f'remaining=20 stuckFor=3 energy=200 allies5m=0 actor={actor}.')


def summary(lines):
    parsed=m.scan(lines)
    return [m.summarize_stop(s,parsed['end']) for s in parsed['stops']]


class StuckReportTests(unittest.TestCase):
    def test_explicit_sprint_exit_and_restart_are_distinct(self):
        rows=summary([move(0),alarm(3),'3.4 UNSTICK exit strength=0 actor=7.',
                      alarm(3.5),'3.8 UNSTICK abort step=sprint reason=muted actor=7.'])
        self.assertTrue(rows[0]['first_step_exit'])
        self.assertEqual(rows[1]['terminal']['kind'],'abort')
        self.assertFalse(rows[1]['first_step_exit'])

    def test_jump_exit_is_not_first_step_success(self):
        rows=summary([move(0),alarm(3),'4.5 UNSTICK step=jump actor=7.',
                      '5 UNSTICK exit strength=0 actor=7.'])
        self.assertEqual(rows[0]['terminal']['kind'],'exit')
        self.assertFalse(rows[0]['first_step_exit'])

    def test_retained_sensor_age_is_only_a_confirmed_alarm_mechanism(self):
        rows=summary([move(0),alarm(3),'3.4 UNSTICK exit actor=7.',alarm(3.53)])
        self.assertEqual(rows[1]['classification']['cause'],'other_recovery_rearm')
        self.assertEqual(rows[1]['classification']['physical_cause'],'unknown')

    def test_death_prevents_cross_life_success_and_revive_is_idempotent(self):
        rows=summary([move(0),alarm(3),'3.5 death observed EntityId=7 health=0.',
                      '4 PS REVIVE SEEN EntityId=7 health=100 source=wave.',
                      '4 PS REVIVE SEEN EntityId=7 health=100 source=wave.',
                      move(4),alarm(7),'8 UNSTICK exit strength=0 actor=7.'])
        self.assertEqual([r['life'] for r in rows],[0,1])
        self.assertEqual(rows[0]['terminal']['kind'],'censored_life')
        self.assertFalse(rows[0]['first_step_exit'])
        self.assertTrue(rows[1]['first_step_exit'])

    def test_trace_health_zero_also_closes_life(self):
        rows=summary([move(0),alarm(3),move(4,hp=0),move(5,hp=0),
                      move(6),alarm(9)])
        self.assertEqual([r['life'] for r in rows],[0,1])

    def test_slot_reused_by_different_actor_does_not_close_chain(self):
        rows=summary([move(0),alarm(3),alarm(3.1,actor=8),
                      '3.2 #1 UNSTICK exit actor=8.', '3.3 #1 UNSTICK failed actor=7.'])
        self.assertEqual([r['terminal']['kind'] for r in rows],['failed','exit'])

    def test_union_and_attribution_do_not_double_count_overlapping_places(self):
        self.assertEqual(m.union_seconds([(0,5),(3,7),(9,10)]),8)
        stops=[dict(run='r',actor=7,life=0,line=1,site=1,v=(0,5)),
               dict(run='r',actor=7,life=0,line=2,site=2,v=(3,7)),
               dict(run='r',actor=8,life=0,line=3,site=2,v=(0,5))]
        self.assertEqual(dict(m.attribute_seconds(stops,lambda s:s['v'])),{1:5,2:7})

    def test_time_reset_excludes_next_level(self):
        parsed=m.scan([move(601),alarm(604),move(0),alarm(3)])
        self.assertEqual(len(parsed['stops']),1)
        self.assertEqual(len(parsed['warnings']),1)

    def test_neighbours_and_old_state_are_explicit(self):
        rows=summary(['0 MOVE DECISION actor=7 move=0 reason=hold_inside goal=(5,0,3)',
                      move(20,actor=8,x=1),move(20,actor=9,x=2,hp=0),
                      move(19,actor=10,x=2),move(20),alarm(20.1)])
        self.assertEqual([n['actor'] for n in rows[0]['neighbours']],[8])
        self.assertEqual(rows[0]['state']['MOVE DECISION']['age'],20.1)
        self.assertEqual(rows[0]['classification']['confidence'],'unknown')

    def test_empty_and_incomplete_rows_are_not_fabricated_alarms(self):
        self.assertEqual(m.scan(['garbage','3 UNSTICK step=sprint actor=7.'])['stops'],[])
        self.assertEqual(m.scan([move(1,kind='human'),alarm(3)])['counts'].get('MOVE TRACE',0),0)
        self.assertRaises(ValueError,m.xyz,'(nan,0,0)')

    def test_followup_gap_does_not_prove_durable_success(self):
        rows=summary([move(0),alarm(3),'3.5 UNSTICK exit actor=7.',move(63)])
        self.assertFalse(rows[0]['complete_60'])
        self.assertEqual(rows[0]['residence']['kind'],'trace_gap')

    def test_full_followup_and_physical_departure(self):
        rows=summary([move(0),alarm(3),'3.5 UNSTICK exit actor=7.']+
                     [move(t,x=20) for t in range(4,64)])
        self.assertTrue(rows[0]['complete_60'])
        self.assertEqual(rows[0]['departure_seconds'],1)
        self.assertEqual(rows[0]['residence']['kind'],'left_place')

    def test_cli_json_deduplicates_and_counts_same_actor_recurrence(self):
        with tempfile.TemporaryDirectory() as tmp:
            series=Path(tmp)/'series'
            run=series/'run-01'
            (run/'Logs').mkdir(parents=True)
            log=run/'Logs/server.bots.log'
            log.write_text('\n'.join([move(0),alarm(3),'3.5 UNSTICK exit actor=7.',
                                      alarm(4),'4.5 death observed EntityId=7 health=0',
                                      move(5),alarm(8),'9 UNSTICK exit actor=7.']),encoding='utf8')
            files=m.discover([series,run,log])
            self.assertEqual(len(files),1)
            r=m.report(files)
            self.assertEqual(r['total']['stops'],3)
            self.assertEqual(r['total']['recurrence_within60'],2)
            self.assertEqual(r['total']['recurrence_same_life_within60'],1)
            self.assertEqual(r['sites'][0]['bots'],1)
            self.assertAlmostEqual(sum(s['attributed_stall_seconds'] for s in r['sites']),
                                   r['total']['measured_stall_seconds'])
            process=subprocess.run([sys.executable,'-B',m.__file__,str(series),'--json'],
                                   capture_output=True,text=True,check=True)
            self.assertEqual(json.loads(process.stdout)['total']['stops'],3)


if __name__=='__main__':
    unittest.main()
