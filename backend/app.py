import os, math, hmac, threading
from collections import deque
from datetime import datetime, timezone, timedelta
from flask import Flask, request, jsonify, send_from_directory
from pathlib import Path
import psycopg
from psycopg.rows import dict_row
from demo_data import dashboard_demo

DIST = Path(__file__).resolve().parents[1] / 'frontend' / 'dist'
app = Flask(__name__, static_folder=str(DIST), static_url_path='/assets-root')
app.config['MAX_CONTENT_LENGTH'] = 8192
BUOY = os.getenv('BUOY_ID', 'WP-01')
LIVE_READINGS = deque(maxlen=5000)
LIVE_LOCK = threading.Lock()
LIVE_KEYS = {'temperature_c': 'temperature', 'turbidity_ntu_estimate': 'turbidity'}

FIELDS = {'temperature_c': ('temp','temperature_error'), 'turbidity_ntu_estimate': ('turb','turbidity_error'), 'turbidity_pin_mv': ('pin','turbidity_error'), 'turbidity_sensor_mv': ('voltage','turbidity_error')}

def db():
    return psycopg.connect(os.environ['DATABASE_URL'], row_factory=dict_row, connect_timeout=5)

def measurements(payload):
    if not isinstance(payload, dict): raise ValueError('Expected JSON object')
    result = []
    for field,(suffix,error) in FIELDS.items():
        v = payload.get(field)
        if payload.get(error) != 0 or v is None: continue
        if isinstance(v,bool) or not isinstance(v,(int,float)) or not math.isfinite(v): raise ValueError('Invalid '+field)
        result.append((BUOY+'-'+suffix,v))
    return result

def live_measurements(payload):
    if not isinstance(payload, dict):
        raise ValueError('Expected JSON object')
    collected = {}
    for source, kind in LIVE_KEYS.items():
        value = payload.get(source)
        error_field = 'temperature_error' if kind == 'temperature' else 'turbidity_error'
        # Firmware reports 0 on success. Allow missing errors in manual test payloads.
        if payload.get(error_field, 0) != 0 or value is None:
            continue
        if isinstance(value, bool) or not isinstance(value, (int, float)) or not math.isfinite(value):
            raise ValueError('Invalid ' + source)
        if kind == 'temperature' and not -50 <= value <= 100:
            raise ValueError('Temperature out of range')
        if kind == 'turbidity' and value < 0:
            raise ValueError('Turbidity out of range')
        collected[kind] = float(value)
    return collected


def hybrid_dashboard(hours):
    # Sample data is only used for the unwired pH and ammonia channels.
    snapshot = dashboard_demo(BUOY, hours)
    now = datetime.now(timezone.utc)
    since = now - timedelta(hours=hours)
    with LIVE_LOCK:
        history = [(t, vals.copy()) for t, vals in LIVE_READINGS if t >= since]
        latest = LIVE_READINGS[-1] if LIVE_READINGS else None

    demo_types = {'ph', 'ammonia'}
    snapshot['sensors'] = [s for s in snapshot['sensors'] if s['type'] in demo_types]
    snapshot['trends'] = [r for r in snapshot['trends'] if r['type'] in demo_types]
    snapshot['recent'] = [r for r in snapshot['recent'] if r['type'] in demo_types]
    snapshot['alerts'] = [a for a in snapshot['alerts'] if a['type'] in demo_types]

    for kind, suffix, unit in [('temperature', 'temp', '°C'), ('turbidity', 'turb', 'NTU')]:
        last = next(((t, vals[kind]) for t, vals in reversed(history) if kind in vals), None)
        # If an old reading was recorded outside the selected chart range, still show
        # it as the most recently received value with its actual timestamp.
        if last is None and latest is not None:
            with LIVE_LOCK:
                last = next(((t, vals[kind]) for t, vals in reversed(LIVE_READINGS) if kind in vals), None)
        snapshot['sensors'].append(dict(
            sensor_id=f'{BUOY}-{suffix}', buoy_id=BUOY, type=kind, unit=unit,
            time_interval=10, value=last[1] if last else None,
            previous=None, timestamp=last[0].isoformat() if last else None,
            source='live' if last else 'waiting'))

    for t, vals in history:
        for kind, value in vals.items():
            record = dict(type=kind, timestamp=t.isoformat(), value=value)
            snapshot['trends'].append(record)
            snapshot['recent'].append(record)
    snapshot['recent'] = sorted(snapshot['recent'], key=lambda r: r['timestamp'], reverse=True)[:80]
    snapshot['trends'].sort(key=lambda r: r['timestamp'])
    snapshot['demo'] = False
    snapshot['hybrid'] = True
    snapshot['live_received_at'] = latest[0].isoformat() if latest else None
    snapshot['simulated_types'] = ['ph', 'ammonia']
    return snapshot


@app.post('/api/ingest')
def ingest():
    key = os.getenv('INGEST_TOKEN','')
    if not key or not hmac.compare_digest(request.headers.get('Authorization',''), 'Bearer '+key): return jsonify(error='Unauthorized'),401
    try: rows = measurements(request.get_json())
    except ValueError as e: return jsonify(error=str(e)),400
    if os.getenv('HYBRID_MODE') == '1':
        try: vals = live_measurements(request.get_json())
        except ValueError as e: return jsonify(error=str(e)),400
        if not vals: return jsonify(inserted=0),202
        with LIVE_LOCK:
            LIVE_READINGS.append((datetime.now(timezone.utc), vals))
        return jsonify(inserted=len(vals), stored='memory'),201
    stamp = datetime.now(timezone.utc)
    with db() as conn:
        with conn.cursor() as cur:
            cur.executemany('INSERT INTO sensor_readings(sensor_id,value,timestamp) VALUES (%s,%s,%s)', [(s,v,stamp) for s,v in rows])
    return jsonify(inserted=len(rows)),201

@app.get('/api/dashboard')
def dashboard():
    hours = request.args.get('hours','24')
    if hours not in ('24','168','720'): return jsonify(error='Invalid range'),400
    if os.getenv('HYBRID_MODE') == '1':
        return jsonify(hybrid_dashboard(int(hours)))
    if os.getenv('DEMO_MODE') == '1':
        return jsonify(dashboard_demo(BUOY, int(hours)))
    with db() as conn:
        buoy = conn.execute('SELECT * FROM buoys WHERE buoy_id=%s',(BUOY,)).fetchone()
        if not buoy: return jsonify(error='Buoy not registered'),404
        sensors = conn.execute('''SELECT s.*, r.value,r.timestamp, prior.value AS previous FROM sensors s LEFT JOIN LATERAL (SELECT value,timestamp FROM sensor_readings WHERE sensor_id=s.sensor_id ORDER BY timestamp DESC,reading_id DESC LIMIT 1) r ON true LEFT JOIN LATERAL (SELECT value FROM sensor_readings WHERE sensor_id=s.sensor_id AND timestamp<=r.timestamp-interval '1 day' ORDER BY timestamp DESC,reading_id DESC LIMIT 1) prior ON true WHERE s.buoy_id=%s''',(BUOY,)).fetchall()
        bucket = 300 if hours=='24' else 3600 if hours=='168' else 14400
        trends = conn.execute('''SELECT s.type,to_timestamp(floor(extract(epoch FROM r.timestamp)/%s::integer)*%s::integer) AS timestamp,avg(r.value) AS value FROM sensor_readings r JOIN sensors s USING(sensor_id) WHERE s.buoy_id=%s AND r.timestamp >= now()-(%s::integer * interval '1 hour') GROUP BY 1,2 ORDER BY 2''',(bucket,bucket,BUOY,int(hours))).fetchall()
        recent = conn.execute('''SELECT r.timestamp,s.type,r.value FROM sensor_readings r JOIN sensors s USING(sensor_id) WHERE s.buoy_id=%s AND s.type IN ('ph','turbidity','ammonia','temperature') AND r.timestamp IN (SELECT DISTINCT r2.timestamp FROM sensor_readings r2 JOIN sensors s2 USING(sensor_id) WHERE s2.buoy_id=%s ORDER BY r2.timestamp DESC LIMIT 10) ORDER BY r.timestamp DESC,r.reading_id DESC''',(BUOY,BUOY)).fetchall()
        alerts = conn.execute("SELECT a.*,s.type,s.unit FROM sensor_alerts a JOIN sensors s USING(sensor_id) WHERE s.buoy_id=%s AND a.status='active' ORDER BY trigger_time DESC",(BUOY,)).fetchall()
    return jsonify(buoy=buoy,sensors=sensors,trends=trends,recent=recent,alerts=alerts,demo=False)

@app.get('/api/health')
def health():
    if os.getenv('HYBRID_MODE') == '1' or os.getenv('DEMO_MODE') == '1':
        return jsonify(ok=True, mode='hybrid' if os.getenv('HYBRID_MODE') == '1' else 'demo')
    with db() as conn: conn.execute('SELECT 1')
    return jsonify(ok=True)

@app.errorhandler(psycopg.Error)
def database_error(error):
    app.logger.error('Database operation failed: %s',type(error).__name__)
    return jsonify(error='Database unavailable or query failed'),503

@app.get('/')
def index(): return send_from_directory(DIST,'index.html')
@app.get('/assets/<path:name>')
def assets(name): return send_from_directory(DIST/'assets',name)
