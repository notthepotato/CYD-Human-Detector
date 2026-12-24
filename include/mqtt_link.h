// Reports to an MQTT broker (Home Assistant) over home Wi-Fi: who's here, how many, how near. Off
// unless it's turned on. Runs in its own task, since finding and reaching a broker can take seconds.
#pragma once
#include "mqtt.h"
#include "settings.h"

namespace mqtt_link {

// At start-up and after any setting changed. The task is only started the first time it's turned on.
void configure(const Settings& settings);
void publish(const mqtt::Report& report);  // from the main loop, as often as it likes
// "Off", "Connected", or what's wrong, for the web app.
const char* status();

}  // namespace mqtt_link
