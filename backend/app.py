import os, math, hmac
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

@app.post('/api/ingest')
def ingest():
    key = os.getenv('INGEST_TOKEN','')
    if not key or not hmac.compare_digest(request.headers.get('Authorization',''), 'Bearer '+key): return jsonify(error='Unauthorized'),401
    try: rows = measurements(request.get_json())
    except ValueError as e: return jsonify(error=str(e)),400
    stamp = datetime.now(timezone.utc)
    with db() as conn:
        with conn.cursor() as cur:
            cur.executemany('INSERT INTO sensor_readings(sensor_id,value,timestamp) VALUES (%s,%s,%s)', [(s,v,stamp) for s,v in rows])
    return jsonify(inserted=len(rows)),201

@app.get('/api/dashboard')
def dashboard():
    hours = request.args.get('hours','24')
    if hours not in ('24','168','720'): return jsonify(error='Invalid range'),400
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
