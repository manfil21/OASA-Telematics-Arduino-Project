# System Overview

## Project Summary

This project is an embedded IoT transit information system built on **Arduino UNO R4 WiFi**. It combines **real-time OASA bus arrival data**, **local environmental sensing**, **NTP-based time synchronization**, **LCD output**, and **ThingSpeak cloud telemetry** into a single standalone device.

The system is designed to act as a compact smart stop display for a selected bus stop, while also providing useful local environmental information such as temperature, humidity, and heat index.

---

## Objectives

The main goals of the system are:

- display the next bus arrivals for a configured OASA stop
- provide local temperature and humidity monitoring
- keep accurate time using NTP
- present information clearly on a 16x2 LCD
- periodically upload telemetry data to ThingSpeak
- operate reliably over Wi-Fi with automatic reconnection behavior

---

## System Architecture

The system is organized around a small number of functional blocks:

1. **Wi-Fi Connectivity Layer** 
   Handles wireless connection and reconnection to the network.

2. **HTTP Communication Layer** 
   Sends requests to remote services and reads HTTP responses.

3. **OASA Telematics Integration** 
   Fetches live bus arrival data and resolves route names.

4. **Environmental Sensing Layer** 
   Reads temperature and humidity from the DHT22 sensor.

5. **Time Synchronization Layer** 
   Retrieves current time from an NTP server.

6. **User Interface Layer** 
   Displays bus, sensor, and time information on the LCD.

7. **Cloud Telemetry Layer** 
   Uploads system measurements to ThingSpeak.

---

## Hardware Components

### Main controller
- **Arduino UNO R4 WiFi**

### Peripherals
- **16x2 LCD** in 4-bit parallel mode
- **DHT22** temperature and humidity sensor
- breadboard / jumper wires
- USB or regulated external power source

### Pin mapping

#### LCD
The LCD is initialized as:

```cpp
LiquidCrystal lcd(12, 11, 10, 9, 8, 7);
```

This corresponds to:

- RS → D12
- E → D11
- D4 → D10
- D5 → D9
- D6 → D8
- D7 → D7

#### DHT22

```cpp
#define DHTPIN 2
```

- Sensor data pin → D2

---

## Software Components

The implementation is contained in a single Arduino sketch and uses the following libraries:

- `WiFiS3` for Wi-Fi communication
- `WiFiUdp` for UDP transport
- `NTPClient` for time synchronization
- `ArduinoJson` for JSON parsing
- `LiquidCrystal` for LCD control
- `DHT` for environmental sensing

---

## Functional Description

### 1. Wi-Fi connection management
At startup, the board connects to the configured Wi-Fi network. During operation, the system continuously checks connectivity and reconnects automatically whenever needed.

### 2. OASA telematics data retrieval
The device contacts the OASA telematics service and requests bus arrivals for a specific stop code. From the received data, it selects the **two earliest distinct routes** and prepares them for display.

The system also resolves each route code into a readable route name and stores that information in a small in-memory cache to reduce repeated requests.

### 3. Environmental monitoring
The DHT22 sensor provides:

- temperature in degrees Celsius
- relative humidity percentage

The system also computes a **heat index** value based on the current sensor readings.

### 4. Time synchronization
The device synchronizes with an NTP server and uses the retrieved epoch time to display local time and date information.

### 5. LCD presentation
The LCD alternates between display modes so that multiple kinds of information can be shown using only two lines:

- **Bus arrivals view**
- **Environment / time view**

Within the environment view, the screen alternates between:

- temperature and humidity
- current time and date

### 6. ThingSpeak telemetry
At regular intervals, the system uploads selected measurements to ThingSpeak. This allows remote logging and dashboard visualization of sensor and status data.

---

## Data Flow

The system operates in the following sequence:

1. power on the Arduino board
2. initialize LCD, sensor, Wi-Fi, and time client
3. connect to Wi-Fi
4. fetch live arrivals from OASA
5. fetch or retrieve cached route names
6. read temperature and humidity from the DHT22
7. update NTP time
8. refresh LCD content based on the active screen mode
9. send periodic telemetry to ThingSpeak
10. repeat continuously inside the main loop

---

## External Services

### OASA Telematics API
Used for:
- retrieving stop arrival predictions
- resolving route names

### NTP Server (`pool.ntp.org`)
Used for:
- obtaining current network time

### ThingSpeak API
Used for:
- uploading sensor and status data for cloud monitoring

---

## Timing Behavior

The system uses non-blocking timing based on `millis()` for its periodic tasks.

### Main intervals
- bus arrival refresh: **every 30 seconds**
- ThingSpeak upload: **every 60 seconds**
- environment/time subview toggle: **every 10 seconds**
- environment screen refresh: **every 250 ms**

This approach allows the device to perform multiple periodic actions without relying on long blocking delays.

---

## Output Information

### LCD output
The LCD presents:

- next two bus arrivals
- route labels
- temperature
- humidity
- current time
- current date

### Cloud output
ThingSpeak receives values such as:

- temperature
- humidity
- heat index
- Wi-Fi signal strength
- next bus ETA

---

## Route Name Caching

To improve efficiency, the system stores recently resolved route names in a small RAM-based cache. When a route code appears again, its display name can be retrieved locally instead of requesting it again from the API.

This reduces network traffic and improves responsiveness.

---

## Reliability Features

The project includes several practical reliability mechanisms:

- automatic Wi-Fi reconnection
- repeated connection attempts for HTTP requests
- support for chunked HTTP responses
- fallback-friendly behavior for unavailable data
- periodic refresh scheduling using `millis()`

These design choices make the system suitable for continuous unattended operation.

---

## Typical Use Case

A user powers the device near a bus stop or in an indoor demo setup. After connecting to Wi‑Fi, the system starts showing the next arriving buses for the configured stop, while also displaying local temperature, humidity, and time. At the same time, the same measurements are pushed to ThingSpeak for remote observation.

---

## Future Expansion Ideas

This system can be extended in several ways, for example:

- support for more than one stop code
- larger or graphical display
- button-based screen navigation
- buzzer or LED alerts for imminent arrivals
- SD card logging
- multiple environmental sensors
- enclosure for permanent field installation

---

## Conclusion

This project demonstrates a complete small-scale IoT system that combines **embedded programming**, **network communication**, **API integration**, **sensor monitoring**, **time synchronization**, **local display output**, and **cloud telemetry** in one practical application.

It is suitable as a university embedded systems, IoT, or smart-city style project and provides a clear example of how physical devices can combine live online data with local sensing in real time.
