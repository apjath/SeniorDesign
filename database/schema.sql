CREATE TABLE IF NOT EXISTS buoys (buoy_id TEXT PRIMARY KEY,name TEXT NOT NULL,location TEXT,connection_status TEXT,battery_level DOUBLE PRECISION);
CREATE TABLE IF NOT EXISTS sensors (sensor_id TEXT PRIMARY KEY,buoy_id TEXT NOT NULL REFERENCES buoys(buoy_id),type TEXT NOT NULL,unit TEXT,time_interval INTEGER);
CREATE TABLE IF NOT EXISTS sensor_readings (reading_id BIGSERIAL PRIMARY KEY,sensor_id TEXT NOT NULL REFERENCES sensors(sensor_id),timestamp TIMESTAMPTZ NOT NULL DEFAULT NOW(),value DOUBLE PRECISION NOT NULL);
CREATE TABLE IF NOT EXISTS sensor_alerts (alert_id BIGSERIAL PRIMARY KEY,sensor_id TEXT NOT NULL REFERENCES sensors(sensor_id),severity TEXT NOT NULL,status TEXT NOT NULL,trigger_time TIMESTAMPTZ NOT NULL DEFAULT NOW());
CREATE INDEX IF NOT EXISTS readings_sensor_time ON sensor_readings(sensor_id,timestamp DESC);
