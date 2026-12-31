"""Run with python -m unittest discover -s tests -v."""
import json
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


class AlignmentTests(unittest.TestCase):
    def test_hardware_metadata(self):
        config = (ROOT / "include/config.h").read_text(encoding="utf-8")
        constants = dict(re.findall(r'static const int (\w+) = (\d+);', config))
        hw = json.loads((ROOT / "data/hw_config.json").read_text(encoding="utf-8"))
        for servo in hw['servos']:
            self.assertEqual(servo['pin'], int(constants[f'SERVO{servo["id"]}_PIN']))
        self.assertEqual([m['has_encoder'] for m in hw['motors']], [False,False,True,True])
        for motor in hw['motors'][2:]:
            for phase in ['A','B']:
                self.assertEqual(motor['enc_'+phase.lower()], int(constants[f'ENCODER_M{motor["id"]}_PIN_{phase}']))
        for key, suffix in {'lego_button':'LEGO_BUTTON','ultrasonic_trig':'ULTRASONIC_TRIG','ultrasonic_echo':'ULTRASONIC_ECHO','digital_input':'DIGITAL_INPUT','analog_input':'ANALOG_INPUT'}.items():
            self.assertEqual(hw['user_pins'][key], int(constants[f'USER_{suffix}_PIN']))
        self.assertEqual(hw['amb82_direct_uart']['rx'], int(constants['AMB82_UART_RX_PIN']))
        self.assertEqual(hw['amb82_direct_uart']['tx'], int(constants['AMB82_UART_TX_PIN']))
        self.assertFalse(hw['amb82_direct_uart']['default_enabled'])
        motor_header = (ROOT/'lib/AFMotor/src/AFMotor.h').read_text(encoding='utf-8')
        channels = [int(x) for x in re.findall(r'#define PWM\d_CHANNEL (\d+)', motor_header)]
        self.assertEqual(hw['pwm']['motor_channels'], channels)
        timer = lambda ch: (ch // 2) % 4
        self.assertTrue(set(map(timer, channels)).isdisjoint(map(timer, hw['pwm']['general_channels'])))
        self.assertNotIn(hw['pwm']['servo_timer'], set(map(timer, channels + hw['pwm']['general_channels'])))


if __name__ == '__main__':
    unittest.main()
