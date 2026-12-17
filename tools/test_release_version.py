import unittest

from release_version import select


class ReleaseVersionTest(unittest.TestCase):
    def test_first_release(self):
        self.assertEqual(select([], []), "v1.0.0")
        self.assertEqual(select(["v9.0.0-rc.1", "factory-601a"], []), "v1.0.0")

    def test_patch_increment(self):
        self.assertEqual(select(["v1.0.9", "v1.0.10", "v1.0.99-beta"], []), "v1.0.11")
        self.assertEqual(select(["v1.9.9", "v2.0.0"], []), "v2.0.1")

    def test_rerun_reuses_existing_tag(self):
        self.assertEqual(select(["v1.0.0", "v1.0.1"], ["v1.0.0"]), "v1.0.0")
        self.assertEqual(select(["v1.0.0"], ["v1.0.0"], "v1.0.0"), "v1.0.0")

    def test_manual_version(self):
        self.assertEqual(select(["v1.0.0"], [], "v1.1.0"), "v1.1.0")
        for bad in ["v1.0.0", "v0.9.0", "v1.01.0", "v1.0.1-beta", "master"]:
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                select(["v1.0.0"], [], bad)

    def test_patch_overflow(self):
        with self.assertRaises(ValueError):
            select(["v1.0.999999"], [])


if __name__ == "__main__":
    unittest.main()
