"""Offline checks for the Windows practice match report. No game is launched."""
from pathlib import Path
import re
import runpy
import unittest


MATCH = runpy.run_path(str(Path(__file__).with_name("validate-bot-match.py")))
START = re.compile(r"^BEGIN$", re.MULTILINE)


class SpellOrders(unittest.TestCase):
    prefix = "LocalBotCoverShot: "

    def order(self, time):
        return (f"{self.prefix}client=1 ability=Ability_Valkyrie2 reason=cover "
                f"match={time} target=Hero_Chipper")

    def activation(self, time, client=1):
        return f'ABILITY_ACTIVATE time:{time} player:{client} name:"Ability_Valkyrie2"'

    def test_retry_and_other_client(self):
        console = "\n".join([self.order(1), "BEGIN", self.order(10), self.order(500)])
        events = [self.activation(20, 2), self.activation(600)]
        result = MATCH["spell_orders"](console, START, events, self.prefix)
        self.assertEqual([row["activated_ms"] for row in result], [None, 600])

    def test_no_credit_outside_window(self):
        console = "BEGIN\n" + self.order(100)
        result = MATCH["spell_orders"](console, START, [self.activation(99), self.activation(4101)], self.prefix)
        self.assertIsNone(result[0]["activated_ms"])
        self.assertEqual(MATCH["spell_orders"](console, START, [], "LocalBotUltimate: "), [])
        self.assertEqual(MATCH["support_rotations"](console, START), [])


class SupportTrips(unittest.TestCase):
    def test_arrival_damage_and_same_tick_return(self):
        console = ["BEGIN", "LocalBotSupportRoute: client=2 match=50 eta=2.0"]
        for action, time, damage in [("start", 100, 200), ("arrive", 2000, 240),
                                     ("return", 4000, 300), ("back", 4000, 300)]:
            console.append(f"LocalBotSupport: client=2 team=1 event={action} from=2 to=1 "
                           f"time={time} reason=none hero_damage={damage}")
        trip, = MATCH["support_rotations"]("\n".join(console), START)
        self.assertEqual(trip["route"]["eta"], "2.0")
        self.assertEqual(trip["assist_hero_damage"], 60)
        self.assertEqual(trip["back_ms"], trip["return_ms"])


if __name__ == "__main__":
    unittest.main()
