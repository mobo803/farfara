#pragma once
namespace boardvoice {
struct Config {
    char host[200],token[65],ssid[2][33],pass[2][65];
};
void rememberNetwork(const char* ssid,const char* password);
bool loadConfig(Config& config);
bool networkKnown(); // a WLAN is stored on the device
}
