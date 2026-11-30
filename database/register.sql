INSERT INTO buoys(buoy_id,name,location) VALUES ('WP-01','Willow Pond','Willow Pond') ON CONFLICT DO NOTHING;
INSERT INTO sensors(sensor_id,buoy_id,type,unit,time_interval) VALUES
('WP-01-temp','WP-01','temperature','°C',10),('WP-01-turb','WP-01','turbidity','NTU',10),('WP-01-pin','WP-01','pin_voltage','mV',10),('WP-01-voltage','WP-01','sensor_voltage','mV',10),('WP-01-ph','WP-01','ph','pH',NULL),('WP-01-ammonia','WP-01','ammonia','mg/L',NULL) ON CONFLICT DO NOTHING;
