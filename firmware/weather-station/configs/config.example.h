#pragma once

/**
 * @file config.example.h
 * @brief Local network configuration template for the weather station firmware.
 *
 * Copy this file to `configs/<station>.h` (ignored by Git) and adjust the
 * values for that device. Use `just compile <station>` or `just flash <station>`
 * so a temporary `config.h` is created only during build and removed afterward.
 * Every station on the same LAN must use a unique MAC address.
 */

// Backend HTTP server configuration
const IPAddress SERVER_IP(192, 168, 1, 100); // IP address of the host running the Go API
const uint16_t SERVER_PORT = 8080;           // TCP port of the Go API

// Non-const because Ethernet.begin() expects a mutable uint8_t* buffer.
// Generate a random locally administered unicast MAC with:
//   python3 -c "import random; print(', '.join(f'0x{b:02X}' for b in [0x02, *[random.randrange(256) for _ in range(5)]]))"
byte mac[] = { 0xDE, 0xAD, 0xBE, 0xEF, 0xFE, 0xED }; // Unique MAC address on your local network

// Per-station behavior settings
const uint8_t DISPLAY_INTENSITY        = 3;     // LED matrix brightness (0-15)
const unsigned long POST_INTERVAL_MS   = 60000; // Interval between HTTP POST /dados submissions (ms)
