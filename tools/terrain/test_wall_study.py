import unittest

from wall_study import lags, role, runs, sample, score


class WallStudyTests(unittest.TestCase):
    def test_native_alignment(self):
        t = dict(planes=[[f'{i:04X}P' for i in range(n,n+6)] for n in (1,7)],side=0)
        self.assertEqual(sample(t,'fg'),'0009,000A,000B,000C')
        self.assertEqual(sample(t,'bg'),'0001,0002,0003,0004')
        t['side'] = 1
        self.assertEqual(sample(t,'fg'),'0007,0008,0009,000A')
        self.assertEqual(sample(t,'bg'),'0003,0004,0005,0006')

    def test_roles_and_spacing(self):
        self.assertEqual([role(dict(depth=3,k=i)) for i in range(3)],['Top','Middle','Bottom'])
        self.assertEqual(role(dict(depth=1,k=0)),'Single')
        lines = list(runs([dict(room=1,side=0,x=x,y=2,z=2,k=0,depth=2,pixels=x%2)
                           for x in (0,1,2,3,5)]))
        self.assertEqual(list(map(len,lines)),[4,1])
        self.assertEqual(lags(lines)[0],[3,0,1])
        self.assertEqual(lags(lines)[1][:2],[2,2])

    def test_votes_exclude_entire_map(self):
        items = [dict(room=i,pixels=i) for i in (1,1,1,2)]
        self.assertEqual(score(items,lambda t:0),0)
