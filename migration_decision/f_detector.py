"""Frozen candidate-1 numeric inference, copied from v3/v5/v6/v9.
No fitting/calibration, GT, policy, future samples or workflow dependency.
See SOURCE.md for original files and exact export contract.
"""
from collections import defaultdict, deque
from dataclasses import dataclass
import math
import statistics

FOLDS=5
MIN_PEERS=40
MIN_LOG_SPAN=math.log(1.5)
HORIZON=100
@dataclass(frozen=True)
class Sample:
    disk: int
    window: int
    count: int
    latency: float | None

def usable(samples):
    return [s for s in samples if s.count>=20 and s.latency is not None
            and math.isfinite(s.latency) and s.latency>=0]

def repeated_median(points):
    """Median of point-wise slope medians; equal x pairs do not define slopes."""
    slopes = []
    for x, y in points:
        one = [(v - y) / (u - x) for u, v in points if abs(u - x) > 1e-12]
        if one:
            slopes.append(statistics.median(one))
    if not slopes:
        raise ValueError("no distinct pressure values")
    b = statistics.median(slopes)
    return statistics.median(y - b * x for x, y in points), b

def history_expected(s, model, adaptation):
    x = math.log(s.count)
    if adaptation != "disk_history":
        return max(.001, model["a"]+model["b"]*x), 0., True
    curve = model["disk_curves"].get(str(s.disk))
    if curve is None or not curve["knots"]:
        return None, None, False
    points = curve["knots"]
    outside = max(points[0][0]-x, x-points[-1][0], 0.)
    if x <= points[0][0]:
        return max(.001, points[0][1]), outside, True
    for (x0,y0),(x1,y1) in zip(points, points[1:]):
        if x <= x1:
            return max(.001, y0+(y1-y0)*(x-x0)/(x1-x0)), outside, True
    return max(.001, points[-1][1]), outside, True

def project_samples(samples, location, adaptation, base_features=None):
    if adaptation not in ('pooled', 'disk_history', 'frozen'):
        raise ValueError("unknown v5 adaptation")
    windows, seen = defaultdict(list), set()
    previous = -1
    for index, s in enumerate(samples):
        if s.window < previous or (s.disk,s.window) in seen:
            raise ValueError("unique increasing one-seed disk-bin keys required")
        previous = s.window
        seen.add((s.disk,s.window))
        if not 0 <= s.window < HORIZON:
            raise ValueError("v5 calibrated horizon is 100 bins")
        windows[s.window].append((index,s))
    result = [None]*len(samples)
    for entries in windows.values():
        points = []
        for index,s in entries:
            if usable([s]):
                y, distance, valid = history_expected(s,location,adaptation)
                if valid:
                    points.append((s,y,distance))
        fits = {}
        for fold in range(FOLDS):
            peers = [(s,y) for s,y,_ in points if s.disk%FOLDS != fold]
            xs = [math.log(s.count) for s,_ in peers]
            span = max(xs)-min(xs) if xs else 0.
            valid = adaptation == "frozen" or len(peers)>=MIN_PEERS and span>=MIN_LOG_SPAN
            a,b,scale = 0.,0.,1.
            if valid and adaptation != "frozen":
                # Equal pressure ranges cannot masquerade as many independent x's.
                ordered = sorted(peers,key=lambda p:(p[0].count,p[0].disk))
                size = max(5,math.ceil(len(ordered)/8))
                centers = [(statistics.median(math.log(s.count) for s,_ in chunk),
                            statistics.median(s.latency-y for s,y in chunk))
                           for start in range(0,len(ordered),size)
                           for chunk in (ordered[start:start+size],) if len(chunk)>=5]
                if len(set(x for x,_ in centers)) < 2:
                    valid = False
                else:
                    a,b = repeated_median(centers)
                    zs = [(s.latency-y-a-b*math.log(s.count))*math.sqrt(s.count) for s,y in peers]
                    center = statistics.median(zs)
                    scale = max(1e-6,1.4826*statistics.median(abs(z-center) for z in zs))
            fits[fold] = (a,b,scale,valid,len(peers),span)
        for index,s in entries:
            a,b,scale,valid,n,span = fits[s.disk%FOLDS]
            base,distance,history_valid = history_expected(s,location,adaptation) if usable([s]) else (None,None,False)
            good = valid and history_valid
            f = dict(available=bool(good),expected=None,z=None,correction=None,raw_z=None,
                     delta_intercept=a,delta_slope=b,peers=n,peer_log_span=span,
                     ood=int(bool(usable([s])) and not location["min_pressure"]<=s.count<=location["max_pressure"]),
                     noise_scale=scale,history_expected=base,history_extrapolation=distance,
                     history_missing=int(not history_valid),local_peers=0,local_max_distance=None,
                     peer_extrapolation=distance,local_correction=0.,local_proposal=0.,local_clipped=0,
                     global_guard_width=None)
            if good:
                change = a+b*math.log(s.count)
                expected = max(.001,base+change)
                z = (s.latency-expected)*math.sqrt(s.count)
                f.update(expected=expected,raw_z=z,z=z/scale,correction=change)
            result[index] = f
    return result

def project_contrast(samples, model, adaptation):
    if adaptation != 'contrast_offset':
        raise ValueError('only frozen candidate-1 history is supported')
    result=project_samples(samples, model, 'disk_history')
    for s,f in zip(samples,result,strict=True):
        curve=model.get('disk_curves',{}).get(str(s.disk),{})
        f['history_log_span']=curve.get('log_pressure_span')
        f['history_support']=curve.get('n',0)
    return result

def project(samples, model, scale, base=None):
    if scale not in ('current',):
        raise ValueError('unknown scale')
    result = project_contrast(samples, model, model['history']) if base is None else [dict(f) for f in base]
    for sample, feature in zip(samples, result, strict=True):
        support = model['conditional_support'].get(str(sample.disk))
        bucket = int(sample.count > support['count_cut']) if support else None
        cell = support['cells'][bucket] if support else None
        feature.update(current_z=feature['z'], current_scale=feature['noise_scale'],
            conditional_bucket=bucket, conditional_support_n=cell['n'] if cell else 0,
            conditional_fit_seeds=cell['seeds'] if cell else [],
            conditional_supported=bool(cell and cell['sufficient']),
            conditional_extrapolated=0, conditional_tail_distance=None)
        if scale in ('conditional_quantile', 'conditional_affine'):
            if not cell or not cell['sufficient']:
                feature.update(available=False, z=None)
            elif feature['available']:
                knots, raw = cell['knots'], feature['raw_z']
                distance = max(knots[0][0]-raw, raw-knots[-1][0], 0.)
                z = linear_map(raw, knots) if scale == 'conditional_quantile' else (raw-cell['center'])/(cell['iqr']/NORMAL_IQR)
                feature.update(z=z, conditional_extrapolated=int(distance > 0),
                    conditional_tail_distance=distance,
                    ood=max(feature['ood'], int(not support['min_count'] <= sample.count <= support['max_count'])))
    return result

def bucket_of(sample, model):
    return sum(sample.count > cut for cut in model['pressure_quartiles'])

def evidence(values, method):
    if method == 'min3':
        return min(values)
    if method == 'order2':
        return sorted(values)[1]
    raise ValueError('unregistered temporal evidence')

def predict_chunk(samples, model, histories, previous, features=None):
    features = project(samples, model, model['scale']) if features is None else features
    method = model['calibration_v9'].split('_', 1)[1]
    result = []
    for sample, feature in zip(samples, features, strict=True):
        if not 0 <= sample.window < 100 or sample.window <= previous.get(sample.disk, sample.window-1):
            raise ValueError('unique increasing disk windows within 100-bin horizon required')
        history = histories.setdefault(sample.disk, deque(maxlen=3))
        good = feature['available'] and model['calibration_sufficient']
        if sample.window != previous.get(sample.disk, sample.window-1)+1 or not good:
            history.clear()
        previous[sample.disk] = sample.window
        bucket = bucket_of(sample, model)
        point = model['bucket_upper'][bucket] if good else None
        confirm = model['confirmation_upper'][bucket] if good else None
        suspected = int(good and feature['z'] > point)
        strong = int(good and feature['z'] > confirm)
        if good:
            history.append((feature['z'], strong))
        score = evidence([item[0] for item in history], method) if len(history) == 3 else None
        event = int(good and len(history) == 3 and suspected and (
            all(item[1] for item in history) if method == 'min3' else score > confirm))
        raw_bound = None
        if good:
            if model['scale'] in ('conditional_quantile', 'conditional_affine'):
                support = model['conditional_support'][str(sample.disk)]
                cell = support['cells'][int(sample.count > support['count_cut'])]
                raw_bound = (linear_map(point, [(y, x) for x, y in cell['knots']])
                    if model['scale'] == 'conditional_quantile' else cell['center']+point*cell['iqr']/NORMAL_IQR)
            else:
                raw_bound = point*feature['noise_scale']
        upper = max(.001, feature['expected']+raw_bound/math.sqrt(sample.count)) if good else None
        sr = sample.latency/upper if good else None
        result.append({**feature, 'status': 'insufficient' if not good else 'ready' if len(history) == 3 else 'warming_up',
            'event': event, 'confirmed': event, 'suspected': suspected, 'strong': strong,
            'signal': max(0., sr-1) if good else 0., 'sr': sr, 'upper': upper,
            'raw_residual_bound': raw_bound, 'persistence': None, 'confirmation_bins': 3,
            'bucket': bucket, 'residual_bound': point, 'confirmation_bound': confirm,
            'evidence_score': score, 'evidence_method': method,
            'common_change': int(good and abs(feature['correction'])*math.sqrt(sample.count) > model['common_upper'])})
    return result

class Detector:
    def __init__(self,model):
        if (model['history'],model['scale'],model['calibration_v9'],model['quantile'],model['confirmation_bins'],model['calibrated_horizon']) != ('contrast_offset','current','mirror_min3',.995,3,100):
            raise ValueError('a frozen candidate-1 export is required')
        self.model=model; self.histories={}; self.previous={}
    def update(self,samples):
        return predict_chunk(samples,self.model,self.histories,self.previous)
