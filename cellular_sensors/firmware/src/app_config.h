#ifndef APP_CONFIG_H
#define APP_CONFIG_H

/* TCP endpoint from the supplied cellular client; receiver is server.cpp. */
#define SERVER_IP "54.211.214.222"
#define SERVER_PORT 8080
#define SAMPLE_INTERVAL_MS 2000
#define SEND_INTERVAL_MS 10000
#define CONNECT_TIMEOUT_MS 30000
#define SEND_TIMEOUT_MS 10000

/* Physical divider: sensor OUT -> 22k -> A0/P0.14 -> 10k -> GND. */
#define R_TOP_OHMS 22000
#define R_BOTTOM_OHMS 10000
#define NUM_ADC_SAMPLES 10
#define TELEMETRY_MAX_SIZE 512

#endif
