import os
import unittest
from unittest.mock import patch
import bridge as b


class BridgeTest(unittest.TestCase):
    def setUp(self):
        self.db = b.db_open(":memory:")
        self.addCleanup(self.db.close)
        self.info = {"blockFound":2, "bestDiff":100, "hashRate":1200,"power":21,
                     "pools":[{"stratumUser":"sensitive","stratumPassword":"password"}]}
        self.ops = {"bootId":1, "quietActive":False}

    def poll(self,t):
        return b.ingest(self.db,self.info,self.ops,t)

    def test_baseline_and_reboot(self):
        s=self.poll(100)
        self.assertEqual(s["efficiency"],17.5)
        self.assertNotIn("sensitive",str(s))
        self.info["blockFound"]=3
        self.poll(110)
        self.poll(120)
        self.ops["bootId"]=2
        self.info["blockFound"]=0
        self.poll(130)
        self.info["blockFound"]=1
        self.poll(140)
        e=b.history(self.db,1,145)["events"]
        self.assertEqual(len(e),2)
        self.assertNotEqual(e[0]["id"],e[1]["id"])
        self.assertTrue(all(x["event_type"]=="block_found" for x in e))

    def test_changes_and_outages(self):
        self.poll(100)
        self.info.update(bestDiff=200,hardware_fault="error",pools=[])
        self.poll(110)
        self.poll(1500)
        h=b.history(self.db,1,1510)
        self.assertEqual({e["event_type"] for e in h["events"]},{"pool_changed","fault","new_record"})
        self.assertEqual(h["seconds"],10)
        self.assertAlmostEqual(h["kwh"],21*10/3600000)
        self.assertNotIn("sensitive",str(h))

    def test_discovery(self):
        with patch.object(b,"CONTROL",False):
            self.assertFalse(any(k=="button" for k,_,_ in b.discovery()))
        with patch.object(b,"CONTROL",True):
            self.assertEqual({name for k,name,_ in b.discovery() if k=="button"},set(b.COMMANDS))
        with self.assertRaises(ValueError):
            b.command("change_wallet")

    def test_delivery(self):
        self.poll(100)
        self.info["blockFound"]=3
        self.poll(110)
        with patch.object(b,"notify") as notify:
            b.drain(self.db)
            b.drain(self.db)
            notify.assert_called_once()

if __name__=="__main__":
    unittest.main()
