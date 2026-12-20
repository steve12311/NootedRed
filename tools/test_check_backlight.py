import json
from pathlib import Path
import subprocess
import unittest


class BezelTraceTests(unittest.TestCase):
    def evaluate(self, expression):
        script = Path(__file__).with_name('check_backlight.js').read_text()
        code = script[:script.index('function run(')] + f'function run() {{return {expression}}}'
        result = subprocess.run(['osascript', '-l', 'JavaScript', '-'], input=code, text=True,
                                capture_output=True, check=True, timeout=10)
        return result.stdout

    def trace(self, events, banners=()):
        lines = [json.dumps(dict(machTimestamp=ms * 1000000, subsystem='com.apple.BezelServices',
                                 eventMessage=message)) for ms, message in events]
        lines.extend(json.dumps(dict(machTimestamp=ms * 1000000, subsystem='com.apple.controlcenter',
                                     category='system-banners', eventMessage=message)) for ms, message in banners)
        lines.extend(['unparseable', '{"count":0,"finished":1}'])
        payload = json.dumps('\n'.join(lines))
        return self.evaluate(f'bezelTrace({payload}, 100, 500, 42)')

    def test_missing_display_function(self):
        result = self.evaluate("optionalDisplayFunction('NRedMissingDisplayFunction', ['bool', []]) === null")
        self.assertEqual(result.strip(), 'true')

    def test_banner_target_display_only(self):
        full = ('showOSD: displayID: 42, imageID: continuousBrightness, priority: 500, '
                'msecUntilFade: 1000, value: 1.000000, max: 1.000000')
        prev = full.replace('value: 1.000000', 'value: 0.937500')
        result = self.trace([], [(101, prev), (250, full), (300, prev.replace('42', '43')),
                                 (301, prev.replace('continuousBrightness', 'volume')), (550, prev)])
        self.assertIn('1=0.9375/1 150=1/1', result)
        self.assertIn('last OSD request unavailable, last Control Center receipt 1/1', result)

    def test_callback_order_within_millisecond(self):
        payload = json.dumps('99 0.3000000\n110 1.0000000\n110 0.9437500\n111 0.9687501\n501 0.1\n')
        result = self.evaluate(f'notificationTrace({payload}, 100, 500)')
        self.assertIn('notifications 3', result)
        self.assertIn('10=1 10=0.94375 11=0.9687501', result)

    def test_tahoe_top_step(self):
        values = [0.9562498, 0.9624999, 0.9875, 1, 0.9499998, 0.9437498, 0.9687499, 0.9812499, 0.99375, 0.9749999]
        for inputs, count in [(values, 9), ([0.9374998, 1], 0)]:
            payload = json.dumps(''.join(f'110 {v:.7f}\n' for v in inputs))
            result = self.evaluate(f'notificationTrace({payload}, 100, 500)')
            self.assertIn(f'notifications {len(inputs)}, between 1/16 steps {count}', result)

    def test_round_trip(self):
        result = self.trace([
            (105, 'Display brightness changed from 1.000000 to 0.937500 (delta=-0.062500)'),
            (108, 'Showing metered OSD: graphic:1 duration:1000 priority:500 chiclets:9375 locked:0'),
            (200, 'Display brightness changed from 0.937500 to 1.000000 (delta=0.062500)'),
            (204, 'Showing metered OSD: graphic:1 duration:1000 priority:500 chiclets:10000 locked:0'),
        ])
        self.assertIn('5=1>0.9375(-0.0625) 100=0.9375>1(0.0625)', result)
        self.assertIn('8=9375 104=10000', result)
        self.assertIn('Last logged readback 1, last OSD request 10000/10000', result)

    def test_short_meter_and_long_trace(self):
        result = self.trace([
            (100 + i, 'Showing metered OSD: graphic:1 duration:1000 priority:500 chiclets:625 locked:0')
            for i in range(110)
        ] + [(220, 'Display brightness changed from 0.937500 to 1.000000 (delta=0.062500)'),
             (225, 'Showing metered OSD: graphic:1 duration:1000 priority:500 chiclets:9375 locked:0')])
        self.assertEqual(result.count('=625'), 100)
        self.assertIn('Last logged readback 1, last OSD request 9375/10000', result)

    def test_unavailable_does_not_mean_zero(self):
        meter = 'Showing metered OSD: graphic:1 duration:1000 priority:500 chiclets:10000 locked:0'
        result = self.trace([(99, meter), (501, meter), (110, meter.replace('graphic:1 ', 'graphic:10 ')),
                             (111, meter.replace('locked:0', 'locked:1')), (115, 'private data'),
                             (120, 'Display brightness changed from <private> to <private> (delta=<private>)')])
        self.assertIn('Last logged readback unavailable, last OSD request unavailable', result)
        self.assertNotIn('private', result)


if __name__ == '__main__':
    unittest.main()
