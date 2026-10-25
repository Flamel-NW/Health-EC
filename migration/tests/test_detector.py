import copy
import math
from pathlib import Path
import sys
import unittest
sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
from f_detector import Detector,Sample

def model():
    return dict(a=9.,b=0.,history='contrast_offset',scale='current',calibration_v9='mirror_min3',quantile=.995,confirmation_bins=3,calibrated_horizon=100,
        min_pressure=20,max_pressure=2000,pressure_quartiles=[300,600,900],bucket_upper=[2.]*4,confirmation_upper=[3.]*4,calibration_sufficient=True,common_upper=1000.,
        disk_curves={str(i):dict(knots=[[math.log(20),9.],[math.log(2000),9.]],n=100,log_pressure_span=math.log(100)) for i in range(100)},
        conditional_support={str(i):dict(count_cut=500,cells=[dict(n=50,seeds=[1,2],sufficient=True)]*2) for i in range(100)})

def samples(bin,hot=True):
    return [Sample(d,bin,200+d*9,9.+((d*7)%11-5)*.002+(20 if d==0 and hot else 0)) for d in range(100)]

class Tests(unittest.TestCase):
    def test_confirmation_gap_and_prefix(self):
        a=Detector(model());out=[a.update(samples(b)) for b in range(3)]
        self.assertFalse(out[1][0]['confirmed']);self.assertTrue(out[2][0]['confirmed'])
        b=Detector(model());prefix=[b.update(samples(i)) for i in range(3)]
        self.assertEqual(prefix,out)
        b.update(samples(3,False));self.assertFalse(b.update(samples(4))[0]['confirmed'])
        self.assertFalse(b.update(samples(6))[0]['confirmed'])
    def test_missing_ood_and_horizon(self):
        a=Detector(model());s=samples(0);s[0]=Sample(0,0,19,80.);self.assertEqual(a.update(s)[0]['status'],'insufficient')
        s=samples(1);s[0]=Sample(0,1,2001,80.);self.assertEqual(a.update(s)[0]['ood'],1)
        with self.assertRaises(ValueError):a.update(samples(100))
    def test_fold_exclusion(self):
        a=Detector(model());b=Detector(model());x=samples(0);y=copy.copy(x)
        for d in range(5,100,5):y[d]=Sample(d,0,y[d].count,y[d].latency+100)
        self.assertEqual(a.update(x)[0],b.update(y)[0])
    def test_peer_support(self):
        a=Detector(model());s=[Sample(d,0,500,9.) for d in range(100)]
        self.assertTrue(all(p['status']=='insufficient' for p in a.update(s)))
    def test_duplicate_or_reversed(self):
        a=Detector(model());a.update(samples(1))
        with self.assertRaises(ValueError):a.update(samples(1))
        with self.assertRaises(ValueError):Detector(model()).update(samples(0)+samples(0))

if __name__=='__main__':unittest.main()
