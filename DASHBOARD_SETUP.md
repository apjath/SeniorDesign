# Blue Sense dashboard setup

Blue Sense uses the existing sensor firmware and C++ TCP receiver, Flask, PostgreSQL, React and Recharts. The active receiver is `cellular_sensors/server/server.cpp`, not the legacy root server. One PostgreSQL database stores actual measurements only. Demo data is generated in Python in memory. The dashboard loads a snapshot on page load, browser refresh or chart-range changes; there is no automatic polling.

## 1. Environment configuration

Create `backend/.env` locally and on EC2 as needed:

```dotenv
DATABASE_URL="postgresql://USERNAME:PASSWORD@HOST:5432/postgres?sslmode=require"
DEMO_MODE=1
BUOY_ID=WP-01
INGEST_TOKEN="YOUR_GENERATED_SECRET_TOKEN"
```

Replace placeholders with your RDS credentials and endpoint. URL-encode special characters in the password. For deployment, prefer `sslmode=verify-full` with the RDS CA certificate. Generate the ingestion token once using `openssl rand -hex 32`; use the same token in Flask and the C++ receiver.

Ensure the root `.gitignore` includes:

```gitignore
.env
.env.*
!.env.example
.venv/
node_modules/
__pycache__/
*.pyc
*.pem
dist/
.DS_Store
```

Never commit credentials. Verify with `git check-ignore -v backend/.env`. If credentials were previously pushed, rotate them.

## 2. One-time database setup

The existing tables are `buoys`, `sensors`, `sensor_readings` and `sensor_alerts`. Run the following from the repository root (assuming a shell-compatible `.env` and installed `psql`):

```sh
set -a
source backend/.env
set +a
psql "$DATABASE_URL" -v ON_ERROR_STOP=1 -f database/schema.sql
psql "$DATABASE_URL" -v ON_ERROR_STOP=1 -f database/register.sql
```

Alternatively, execute the SQL files in your PostgreSQL query editor. The schema script ensures tables and indexes exist; registration creates buoy and sensor definitions, not simulated readings.

## 3. Run locally

Terminal 1, from the repository root:

```sh
cd backend
python3 -m venv .venv # first time only
source .venv/bin/activate
pip install -r requirements.txt # first time or dependency changes
pip install python-dotenv # if not already installed
flask --app app run --host 127.0.0.1 --port 5000
```

Add `python-dotenv` to `backend/requirements.txt` so Flask CLI loads `.env` automatically.

Terminal 2, from the repository root:

```sh
cd frontend
npm install # first time or dependency changes
npm run dev
```

Open http://localhost:5173 (or the URL printed by Vite). Vite proxies API requests to Flask on port 5000.

## 4. Switch between simulated and live data

Edit `backend/.env`:

| Setting | Dashboard source | Database required for dashboard |
| --- | --- | --- |
| `DEMO_MODE=1` | Python-generated sample data | No |
| `DEMO_MODE=0` | Actual PostgreSQL records | Yes |

Demo mode generates up to 30 days of readings, two active alerts and battery information in memory. It never writes sample readings to PostgreSQL. Live mode shows unavailable or empty measurements until real data exists.

After changing modes, save `.env`, stop Flask with Ctrl+C, and run from the backend directory:

```sh
unset DEMO_MODE DATABASE_URL
flask --app app run --host 127.0.0.1 --port 5000
```

Refresh the browser. React does not need to restart. No code changes are required. Demo mode controls dashboard reads, not actual ingestion; configured physical sensors can continue writing real data in either mode.

## 5. Verify database access

In live mode, open http://localhost:5000/api/health and http://localhost:5000/api/dashboard. The dashboard endpoint verifies that actual data can be queried; an empty readings list is expected before collection begins.

Useful read-only SQL queries:

```sql
SELECT * FROM buoys;
SELECT * FROM sensors;
SELECT COUNT(*) FROM sensor_readings;
SELECT * FROM sensor_readings ORDER BY timestamp DESC LIMIT 20;
SELECT * FROM sensor_alerts WHERE status = 'active';

SELECT sr.timestamp, s.type, sr.value, s.unit, s.buoy_id
FROM sensor_readings sr
JOIN sensors s ON sr.sensor_id = s.sensor_id
ORDER BY sr.timestamp DESC LIMIT 20;
```

If access fails, check credentials, URL encoding, RDS network access and security groups. For private RDS, use EC2 or an SSH tunnel; do not open PostgreSQL to all IP addresses.

## 6. Collect actual sensor data on EC2

SSH into EC2 and update the repository. Create `backend/.env` on EC2 with the real database URL, `DEMO_MODE=0`, buoy ID and ingestion token. RDS must allow PostgreSQL access from EC2.

In one EC2 terminal, start Flask using the backend commands in Section 3. Keep Flask bound to localhost.

In a second EC2 terminal, install dependencies (Ubuntu, first time only), then compile from the repository root:

```sh
sudo apt update
sudo apt install g++ libcurl4-openssl-dev
g++ -std=c++17 -DENABLE_INGEST cellular_sensors/server/server.cpp -lcurl -o /tmp/blue-sense-server
```

Stop the old TCP listener before starting the new one. In the same terminal:

```sh
export INGEST_URL=http://127.0.0.1:5000/api/ingest
export INGEST_TOKEN='SAME_SECRET_AS_FLASK'
/tmp/blue-sense-server 8080
```

Without `-DENABLE_INGEST`, the receiver remains console-only. The receiver forwards JSON to Flask, which validates and inserts valid readings using these mappings:

| Payload field | Sensor ID |
| --- | --- |
| `temperature_c` | `WP-01-temp` |
| `turbidity_ntu_estimate` | `WP-01-turb` |
| `turbidity_pin_mv` | `WP-01-pin` |
| `turbidity_sensor_mv` | `WP-01-voltage` |

Timestamps represent server receipt time. Verify actual ingestion using the SQL queries in Section 5. Refresh the live dashboard to display new readings.

### Optional ingestion test

**Skip this test if the database must contain only real measurements.** It writes artificial readings to the configured database, unlike dashboard demo mode. With Flask and the receiver running on EC2:

```sh
python3 - <<'PY'
import socket, json
p = dict(sequence=1, uptime_ms=10000, temperature_c=22.562,
         temperature_error=0, turbidity_pin_mv=1110,
         turbidity_sensor_mv=3552, turbidity_ntu_estimate=1914,
         turbidity_error=0)
with socket.create_connection(('127.0.0.1', 8080)) as s:
    s.sendall((json.dumps(p) + '\n').encode())
PY
```

## 7. Host the dashboard on EC2 (optional)

From the repository root on EC2:

```sh
cd frontend
npm install
npm run build
cd ../backend
source .venv/bin/activate
pip install gunicorn
set -a
source .env
set +a
gunicorn --bind 127.0.0.1:5000 app:app
```

Stop any existing Flask listener on port 5000 first. Gunicorn requires the environment to be loaded explicitly. Flask serves the compiled frontend at `/`.

From your laptop, establish an SSH tunnel (stop local Flask first if it occupies port 5000):

```sh
ssh -i PATH_TO_KEY.pem -L 5000:127.0.0.1:5000 USER@EC2_HOST
```

Open http://localhost:5000. Keep Flask private until authentication and HTTPS are implemented. For continuous operation, configure persistent services rather than relying on open SSH sessions.

## 8. Troubleshooting and limitations

| Issue | Resolution |
| --- | --- |
| Wrong dashboard mode | Save `.env`, unset old variables, restart Flask, refresh browser |
| `.env` not loading | Install `python-dotenv`; start Flask from `backend/` |
| Foreign key violation | Run `database/register.sql` |
| Unauthorized ingestion | Match ingestion tokens |
| No readings inserted | Check `-DENABLE_INGEST`, ingestion URL and Flask logs |
| Port already in use | Stop the previous listener |

- pH and ammonia hardware, automatic alerts, battery and connection telemetry, calibration, satellite and solar features are not implemented. Sidebar views are simplified; CSV export covers recent rows only.
- Turbidity is estimated; thresholds are illustrative, not validated environmental limits. Sensor intervals are in seconds.
- TCP device authentication and TLS are not implemented in firmware. Restrict port 8080 access wherever possible. Forwarding is synchronous with no persistent retries or deduplication.
- Original integration tests and C++ forwarding compilation passed during development; Python syntax was checked. Run `python cellular_sensors/tests/test_integration.py` from the repository root. The local demo dashboard works; live RDS integration and physical hardware ingestion remain unverified.
