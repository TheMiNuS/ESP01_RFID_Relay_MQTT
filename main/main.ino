// Build with: esp8266@3.0.2
// Libraries: PubSubClient@2.8.0, NTPClient@3.2.1, Time@1.6.1, Timezone@1.2.5, esp8266_mdns@1.1.8
// Time@1.6.1
// Timezone@1.2.4
// Flash: 1MB

#include "config.h"  // Local (not committed): Wi‑Fi, MQTT, OTA hash, topic base

#include <PubSubClient.h>
#include <ESP8266WiFi.h>
#include <EEPROM.h>
#include <stdlib.h>
#include <ArduinoOTA.h>
#include <ESP8266mDNS.h>
#include <WiFiUdp.h>

// Operating Variables.
#define DEFAULT_RELAY_MODE            0           // 0=disabled, 1=manual_mode, 2=pulse.
#define DEFAULT_RELAY_PULSE_DURATION  5           // x0.1s (max 255 / 25.5s).
#define RFID_BANKS                    64          // 64 Banks of 32 bits for RFID Tags numbers.
#define TIMER_BANKS                   16          // 16 Banks of 64 bits for timers devided in 4 sub-banks of 8, 8, 24, 24 bits.
//                                                   The structure of sub-banks is the following:
//                                                        - First 8 bits represents the days, bit 1 = first day, bit2 = second day, and so on until bit 7. All 8 bits at 0 it mean timer is disabled.
//                                                        - Next 8 bits are for future usage.
//                                                        - Next 24 bits represent the number of seconds of the day for the activation.
//                                                        - Last 24 bits represent the number of seconds of the day for the deactivation.
#define FIRMWARE_VERSION              "0.9.4"     // Used to display version in MQTT.
#define RFID_AntiBounceTime           2000        // ms before reading next tag.

// Will put in those variables /topic_base/MAC_ADDRESS/in, out, debug, ... (Initialization in setup() function).
char topic_relay_in[64];                      // in -> Used to command relay.
char topic_relay_out[64];                     // out -> Publish in MQTT Relay status.
char topic_system_info[64];             // out -> Publish in MQTT some informations on the system (CPU, Serial, ...).
char topic_wifi_info[64];               // out -> Publish in MQTT Wifi parameters (SSID, MAC, IP, Netmask, Gateway).
char topic_debug[64];                   // out -> Used to push debug messages (to delete on final version).
char topic_rfid_tags_in[64];            // in <- Receive tag list. Syntax: TAG_Number1,TAG_Number2,...,TAG_Number64, (Stored in EEPROM).
char topic_rfid_tags_out[64];           // out -> Publish tag list stored in EEPROM.
char topic_rfid_tag_read[64];           // out -> Publish in MQTT Tags read and status (TAG_Number,ACCEPTED | TAG_Number,REJECTED).
char topic_relay_mode[64];              // in <- 0=disabled, 1=manual_mode, 2=pulse (stored in EEPROM).
char topic_relay_pulse_duration[64];    // in <- x0.1s (stored in EEPROM).
char topic_first_boot[64];              // in <- 1 to reboot and reset EEPROM to default.
char topic_reboot[64];              // in <- 1 to reboot and reset EEPROM to default.
// Flash addressable space 0x0000 - 0x01FF.
// 0x0000-0x00FF:   For 64 TAGS (Default).
// 0x0100-0x17F:    For 16 timers.
// 0x0180-0x1FC:    Free.
// 0x01FD:          Relay Mode.
// 0x01FE:          Relay Pulse Duration.
// 0x01FF:          First BOOT.
#define MAX_RFID_BANKS        126     // We keep 2 BANKS for configuration variables below.
#define RELAY_MODE            0x01FD  // Relay Mode configuration variable EEPROM Address.
#define RELAY_PULSE_DURATION  0x01FE  // Pulse Duration configuration variable EEPROM Address.
#define FIRST_BOOT            0x01FF  // First Boot magix word configuration variable EEPROM Address.

// Global variables needed by system to operate.
char relay_mode = 0;
char relay_pulse_duration = 0;
char relay_status = 0;
char Buffer[1400];                    // Can contain a 126 TAGS list to publish in MQTT.
WiFiClient wifiClient;
PubSubClient client(wifiClient);
int status = WL_IDLE_STATUS;
const byte close[] = {0xA0, 0x01, 0x01, 0xA2};
const byte open[] = {0xA0, 0x01, 0x00, 0xA1};
const String openString = "0";
const String closeString = "1";
unsigned long Relay_NextExecutionTime = 0;


// For Timers Management.
#include <NTPClient.h>
#include <Timezone.h>
#include <TimeLib.h>
WiFiUDP ntpUDP;
NTPClient timeClient(ntpUDP, "europe.pool.ntp.org", 0, 60000);

#define EEPROM_TIMER_START_ADDRESS 0x100
#define TIMER_SIZE 8 // 64 bits
#define NUM_TIMERS 16 // 16 Timers available.



class MyTimer {
  public:

  typedef void (*RelayONFunction)();
  typedef void (*RelayOFFFunction)();
  RelayONFunction relayON = nullptr;
  RelayOFFFunction relayOFF = nullptr;

    MyTimer() {
        EEPROM.begin(EEPROM_TIMER_START_ADDRESS + NUM_TIMERS * TIMER_SIZE);
        memset(timerStates, 0, sizeof(timerStates));
    }

    void setRelayONFunction(RelayONFunction func) {
        this->relayON = func;
    }

    void setRelayOFFFunction(RelayOFFFunction func) {
        this->relayOFF = func;
    }

    void initializeTimers() {
        for (int i = 0; i < NUM_TIMERS; i++) {
            writeTimer(i, 0ULL); // Initialize all timers to 0
        }
    }

    void disableTimer(int timerNumber) {
        if (timerNumber >= 1 && timerNumber <= NUM_TIMERS) {
            writeTimer(timerNumber - 1, 0ULL);
            timerStates[timerNumber - 1] = 0;
        }
    }

    int countUsedTimers() {
        int count = 0;
        for (int i = 0; i < NUM_TIMERS; i++) {
            if (readTimer(i) != 0ULL) {
                count++;
            }
        }
        return count;
    }

  void subscribeToTimerConfig(PubSubClient &client, const String& macAddress) {
    char topic[100];
    const char* parameters[] = {"enable_time", "disable_time", "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};

      for (int i = 0; i < NUM_TIMERS; i++) {
          for (const char* param : parameters) {
              sprintf(topic, "%s%s/timers_config/%d/%s", topic_base, macAddress.c_str(), i + 1, param);
              client.subscribe(topic);
          }
      }
    }

      void publishTimerStates(PubSubClient &client, const String& macAddress) {
          char topic[100];
          char payload[10];

          for (int i = 0; i < NUM_TIMERS; i++) {
              unsigned long long timerValue = readTimer(i);

              // Publish enable time
              sprintf(topic, "%s%s/timers_status/%d/enable_time", topic_base, macAddress.c_str(), i + 1);
              sprintf(payload, "%lu", (unsigned long)((timerValue >> 24) & 0xFFFFFF));
              client.publish(topic, payload);

              // Publish disable time
              sprintf(topic, "%s%s/timers_status/%d/disable_time", topic_base, macAddress.c_str(), i + 1);
              sprintf(payload, "%lu", (unsigned long)(timerValue & 0xFFFFFF));
              client.publish(topic, payload);

              // Publish day settings
              const char* daysOfWeek[] = { "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};
              for (int j = 0; j < 7; j++) {
                  sprintf(topic, "%s%s/timers_status/%d/%s", topic_base, macAddress.c_str(), i + 1, daysOfWeek[j]);
                  sprintf(payload, "%d", (timerValue >> (56 + j)) & 0x01);
                  client.publish(topic, payload);
              }
          }
      }

        void processTimerConfigMessage(int timerNumber, const String& parameter, const String& value) {
            if (timerNumber < 1 || timerNumber > NUM_TIMERS) return;

            unsigned long long timerValue = readTimer(timerNumber - 1);
            int intValue = value.toInt();

            if (parameter == "enable_time") {
                // Clear the existing enable_time bits and set the new value
                timerValue &= 0xFFFF000000FFFFFFULL; // Clear existing enable_time bits
                timerValue |= (((unsigned long long)(intValue & 0xFFFFFF)) << 24); // Set new enable_time
            } else if (parameter == "disable_time") {
                // Clear the existing disable_time bits and set the new value
                timerValue &= 0xFFFFFFFFFF000000ULL; // Clear existing disable_time bits
                timerValue |= (unsigned long long)(intValue & 0xFFFFFF); // Set new disable_time
            } else {
                // Handle day settings update
                byte dayField = (timerValue >> 56) & 0xFF;
                int dayIndex = -1;
                const char* daysOfWeek[] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};
                for (int i = 0; i < 7; i++) {
                    if (parameter == daysOfWeek[i]) {
                        dayIndex = i;
                        break;
                    }
                }

                if (dayIndex != -1) {
                    if (intValue == 1) {
                        dayField |= (1 << dayIndex);
                    } else {
                        dayField &= ~(1 << dayIndex);
                    }
                    timerValue &= 0x00FFFFFFFFFFFFFFULL; // Clear existing day settings
                    timerValue |= ((unsigned long long)dayField << 56); // Set new day settings
                }
            }

            writeTimer(timerNumber - 1, timerValue);
        }


    void enableTimer(int timerNumber, byte days, int activationTime, int deactivationTime) {
        if (timerNumber < 1 || timerNumber > NUM_TIMERS) return;

        unsigned long long timerValue = 0;
        timerValue |= ((unsigned long long)days) << 56;
        timerValue |= ((unsigned long long)activationTime) << 32;
        timerValue |= (unsigned long long)deactivationTime;

        writeTimer(timerNumber - 1, timerValue);
    }

  void checkTimers(NTPClient &timeClient) {
      int secondsOfDay = timeClient.getHours() * 3600 + timeClient.getMinutes() * 60 + timeClient.getSeconds();

      for (int i = 0; i < NUM_TIMERS; i++) {
          unsigned long long timerValue = readTimer(i); // Read the latest timer configuration
          int state = isTimerActive(i, secondsOfDay, timerValue); // Use the latest configuration

          // Proceed if the state of the timer has changed
          if (state != timerStates[i]) {
            if (state == 1) {
              //Should be ON
              if (relayON != nullptr) {
                relayON();
                timerStates[i] = state;
              }
            }
            else if ((state == 2) | (state == 0)) {
              //Should be OFF
              if (relayOFF != nullptr) {
                relayOFF();
                timerStates[i] = state;
              }
            } 
          }
      }
  }


  private:
    int timerStates[NUM_TIMERS]; // 0: uninitialized, 1: ON, 2: OFF

    void writeTimer(int timerNumber, unsigned long long timerValue) {
        int address = EEPROM_TIMER_START_ADDRESS + timerNumber * TIMER_SIZE;
        for (int i = 0; i < TIMER_SIZE; i++) {
            EEPROM.write(address + i, (timerValue >> (i * 8)) & 0xFF);
        }
        EEPROM.commit();
    }

    unsigned long long readTimer(int timerNumber) {
        unsigned long long timerValue = 0;
        int address = EEPROM_TIMER_START_ADDRESS + timerNumber * TIMER_SIZE;
        for (int i = 0; i < TIMER_SIZE; i++) {
            timerValue |= ((unsigned long long)EEPROM.read(address + i)) << (i * 8);
        }
        return timerValue;
  }

  int isTimerActive(int timerNumber, int secondsOfDay, unsigned long long timerValue) {

      if (timerValue == 0) return 0; // Timer is unconfigured or disabled
    
      byte dayField = (timerValue >> 56) & 0xFF;

      int currentWeekDay = timeClient.getDay(); // 0 for Sunday, 1 for Monday, ..., 6 for Saturday
      bool isTodayActive;

      if (currentWeekDay == 0) { // If today is Sunday
          isTodayActive = dayField & 0x01; // Check the first bit (Sunday)
      } else {
          isTodayActive = dayField & (1 << currentWeekDay); // Check for other days
      }

      if (!isTodayActive) return 0; // Timer is inactive today

      int activationTime = (timerValue >> 24) & 0xFFFFFF;
      int deactivationTime = timerValue & 0xFFFFFF;

      // Activation check
      if (secondsOfDay >= activationTime && secondsOfDay < deactivationTime) {
          if (timerStates[timerNumber] != 1) { // Not already activated
              return 1; // Should be ON
          }
      }

      // Deactivation check
      else if (secondsOfDay >= deactivationTime) {
          if (timerStates[timerNumber] == 1) { // Not already deactivated
              return 2; // Should be OFF
          }
      }

      return timerStates[timerNumber]; // No change in state
  }
};
MyTimer myTimer;



// Manage Relay commands.
void open_relay(void)
{
    Serial.write(open, sizeof(open));
    client.publish(topic_relay_out,"0");  
    relay_status = 0;   
}

void close_relay(void)
{
    if(relay_mode == 1)
   {
    Serial.write(close, sizeof(close));
    client.publish(topic_relay_out,"1");
    relay_status = 1;
   }
   else if(relay_mode == 2)
   {
    Serial.write(close, sizeof(close));
    client.publish(topic_relay_out,"1");
    relay_status = 1;
    Relay_NextExecutionTime = millis() + relay_pulse_duration*100;  
   }
}

void toggle_relay(void)
{
  if(relay_mode == 0)
  {
    // Do nothing relay is disabled in mode 0.
    Serial.printf("Relay is disabled: mode 0\r\n");
    
  }else if(relay_mode == 1)
  {
    // Mode 1: Toggle mode.
    if(relay_status == 0)
    {
      close_relay();
    }else
    {
      open_relay();
    }
    
  }else if (relay_mode == 2)
  {
    // Mode 2: Pulse mode.
    close_relay();
  }
}




// Read a TAG stored in EEPROM (32 Bits per TAG).
unsigned long read_tag_in_eeprom(char bank)
{
  if( (bank < MAX_RFID_BANKS) && (bank >= 0) )
  {
    return ( (EEPROM.read((bank*4))<<24) | (EEPROM.read((bank*4)+1)<<16) | (EEPROM.read((bank*4)+2)<<8) | (EEPROM.read((bank*4)+3)) );
  }
  else
  {
    return 0;
  }
}

void write_tag_in_eeprom(char bank, unsigned long value)
{
  if( (bank < MAX_RFID_BANKS) && (bank >= 0) )
  {
          EEPROM.write( ((bank*4)+3), (value));
          EEPROM.write( ((bank*4)+2), (value >>8));
          EEPROM.write( ((bank*4)+1), (value >>16));
          EEPROM.write( (bank*4), (value >>24));
  }
}




// Fuction used to reset and initialize EEPROM in default mode during the first boot and on user request.
void eeprom_configuration_check(void)
{
    char bank = 0;
    char nbr_tags_enabled = 0;
    char nbr_tags_disabled = 0;

  // 01010101 or 0x55 stored in the EEPROM at FIRST_BOOT address indicate a proper initialization of EEPROM.
  if( EEPROM.read(FIRST_BOOT) != 0x55 )
  {
    Serial.printf("\r\nEEPROM Initialization:");
    // Clear all banks used to store RFID TAGS.
    for (bank = 0; bank < RFID_BANKS; bank++)
    {
      write_tag_in_eeprom(bank, 0);
    }
    // Initialize timers
    myTimer.initializeTimers();
    // Initialize variables to their default status.
    EEPROM.write(RELAY_MODE,DEFAULT_RELAY_MODE);
    EEPROM.write(RELAY_PULSE_DURATION,DEFAULT_RELAY_PULSE_DURATION);
    // Write Magic WORD to indicate that the EEPROM have been initialized and commit all changes.
    EEPROM.write(FIRST_BOOT,0x55);
    if(EEPROM.commit())
    {
      Serial.printf(" OK\r\n");
    }else
    {
      Serial.printf(" FAILED\r\n");
    }
  }
  relay_mode = EEPROM.read(RELAY_MODE);
  relay_pulse_duration = EEPROM.read(RELAY_PULSE_DURATION);
  
  // Read and count stored TAGS in EEPROM.
  for (bank = 0; bank < RFID_BANKS; bank++)
  {
    if ( ((unsigned long)read_tag_in_eeprom(bank) == 0x00000000) || ((unsigned long)read_tag_in_eeprom(bank) == 0xFFFFFFFF) )
    {
      nbr_tags_disabled++;
    }
    else
    {
      nbr_tags_enabled++;
    }
  }
  Serial.printf("\r\nEEPROM Memory map\r\n");
  Serial.printf("  0x0000-0x%04X RFID Tags memory space\r\n",MAX_RFID_BANKS*4);
  Serial.printf("     - 0x0000-0x%04X: TAGS (%d used, %d free)\r\n",RFID_BANKS*4,nbr_tags_enabled,nbr_tags_disabled);
  Serial.printf("     - 0x%04X-0x%04X: Free\r\n",RFID_BANKS*4+1,MAX_RFID_BANKS*4);
  Serial.printf("  0x%04X-0xFFFF Configuration variables memory space\r\n",MAX_RFID_BANKS*4);
  Serial.printf("     - 0x%04X: RELAY_MODE (%d)\r\n",RELAY_MODE,relay_mode);
  Serial.printf("     - 0x%04X: RELAY_PULSE_DURATION (%d)\r\n",RELAY_PULSE_DURATION,relay_pulse_duration);
  Serial.printf("     - 0x%04X: FIRST_BOOT (%02x)\r\n",FIRST_BOOT,EEPROM.read(FIRST_BOOT));
}

// Function to decode RDM6300 HEX and ASCII codes.
char HEXtoCHAR( char hex_ascii_value)
{
  char value = 0;
  
  if ((hex_ascii_value <= 0x39) & (hex_ascii_value >= 0x30))
  {
      value = hex_ascii_value - 48;
  } else if ((hex_ascii_value <= 0x46) & (hex_ascii_value >= 0x41))
  {
      value = (hex_ascii_value - 65) + 10;
  }
  return value;
}

void decode_tag(char* rfid_frame)
{
  char i,j=0;
  char tag_found = 0;
  char read_tag[21];
  char tb[6];
  char bank=0;
  static unsigned long RFID_NextExecutionTime;

  //Anti Bouncing as Reader loop on card number until it is present.
  if ( (RFID_NextExecutionTime < millis()) ||  (millis() < (RFID_NextExecutionTime - RFID_AntiBounceTime)) )
  {
    RFID_NextExecutionTime = millis() + RFID_AntiBounceTime;
    
    // Decode TAG Number.
    // 10 characters containing
    j=0;
    for (i=0; i <= 10; i=i+2)
    {
        tb[j] = (HEXtoCHAR(rfid_frame[i]) << 4) | HEXtoCHAR(rfid_frame[i+1]);
        j++;
    }
    
    // Check if tag have a valid checksum.
    // tb 5 = 8 bits Checksum.
    // tb 1-4 = 32 bits RFID Tag MSB-LSB.
    // tb 0 = 8 bits RFID Headers (tag version).
    if ( tb[5] = tb[0] ^ tb[1] ^ tb[2] ^ tb[3] ^ tb[4] )
    {
        //TAG Checksun is valid searching in EEPROM if present.

        for (bank=0; bank < RFID_BANKS; bank++)
        {
              if( (((unsigned long)read_tag_in_eeprom(bank) ) == ((unsigned long)((tb[1]<<24)|(tb[2]<<16)|(tb[3]<<8)|tb[4]))) && ((unsigned long)read_tag_in_eeprom(bank) != 0) )
              {
                tag_found = 1;
              }
        }
        if ( tag_found == 1 )
        {
            //TAG Found in the EEPROM
            sprintf(read_tag,"%lu,ACCEPTED",(tb[1]<<24)|(tb[2]<<16)|(tb[3]<<8)|tb[4]);
            client.publish(topic_rfid_tag_read, read_tag);
            toggle_relay();           
        }
        else
        {
            //TAG not found in the EEPROM
            sprintf(read_tag,"%lu,REJECTED",(tb[1]<<24)|(tb[2]<<16)|(tb[3]<<8)|tb[4]);
            client.publish(topic_rfid_tag_read, read_tag);             
        }            
    }
    else
    {
        //TAG Checksum is invalid.
        Serial.println("TAG Checksum is invalid consider checking if the checksum is done on 8 or 10 Bytes");
    }
  }
}

// Initialize System, variables and configuration.
void setup()
{
  Serial.begin(9600);
  EEPROM.begin(512);
  delay(500);

  // For Timers Initialization.
  myTimer.setRelayONFunction(close_relay);
  myTimer.setRelayOFFFunction(open_relay);

  // Time client setup
  timeClient.begin();

  // Display on console some informations on the system.
  Serial.println("\r\n\r\n\r\n\r\nESP8266EX: System is Booting.");
  Serial.printf("ESP8266EX: CPU Serial number %u\r\n", ESP.getChipId());
  Serial.printf("ESP8266EX: CPU Frequency %d MHz\r\n", ESP.getCpuFreqMHz());
  Serial.printf("ESP8266EX: Free Heap size %d\r\n", system_get_free_heap_size());
  Serial.printf("ESP8266EX: Boot Version %d\r\n\r\n", system_get_boot_version());

  Serial.printf("Firmware Version: %s\r\n\r\n", FIRMWARE_VERSION);

  eeprom_configuration_check();
 
  // Initialize Topics Variables.
  sprintf(topic_relay_in,"%s%s/relay-in",topic_base,WiFi.macAddress().c_str());
  sprintf(topic_relay_out,"%s%s/relay-out",topic_base,WiFi.macAddress().c_str());
  sprintf(topic_system_info,"%s%s/system-info",topic_base,WiFi.macAddress().c_str());
  sprintf(topic_wifi_info,"%s%s/wifi-info",topic_base,WiFi.macAddress().c_str());
  sprintf(topic_debug,"%s%s/debug",topic_base,WiFi.macAddress().c_str());
  sprintf(topic_rfid_tags_in,"%s%s/rfid-tags-in",topic_base,WiFi.macAddress().c_str());
  sprintf(topic_rfid_tags_out,"%s%s/rfid-tags-out",topic_base,WiFi.macAddress().c_str());
  sprintf(topic_rfid_tag_read,"%s%s/rfid-tag-read",topic_base,WiFi.macAddress().c_str());
  sprintf(topic_relay_mode,"%s%s/relay-mode",topic_base,WiFi.macAddress().c_str());
  sprintf(topic_relay_pulse_duration,"%s%s/relay-pulse-duration",topic_base,WiFi.macAddress().c_str());
  sprintf(topic_first_boot,"%s%s/first-boot",topic_base,WiFi.macAddress().c_str());
  sprintf(topic_reboot,"%s%s/reboot",topic_base,WiFi.macAddress().c_str());


  // OTA Setup Section
  ArduinoOTA.setPort(8266);
  ArduinoOTA.setHostname(WiFi.macAddress().c_str());
  ArduinoOTA.setPasswordHash(OTA_Password_Hash);
  ArduinoOTA.onStart([]() {
    String type;
    if (ArduinoOTA.getCommand() == U_FLASH) {
      type = "sketch";
    } else { // U_FS
      type = "filesystem";
    }
    Serial.println("Start updating " + type);
  });
  ArduinoOTA.onEnd([]() {
    Serial.println("\r\nEnd");
  });
  ArduinoOTA.onProgress([](unsigned int progress, unsigned int total) {
    Serial.printf("Progress: %u%%\r", (progress / (total / 100)));
  });
  ArduinoOTA.onError([](ota_error_t error) {
    Serial.printf("Error[%u]: ", error);
    if (error == OTA_AUTH_ERROR) {
      Serial.println("Auth Failed");
    } else if (error == OTA_BEGIN_ERROR) {
      Serial.println("Begin Failed");
    } else if (error == OTA_CONNECT_ERROR) {
      Serial.println("Connect Failed");
    } else if (error == OTA_RECEIVE_ERROR) {
      Serial.println("Receive Failed");
    } else if (error == OTA_END_ERROR) {
      Serial.println("End Failed");
    }
  });
}





// Manage MQTT and WIFI connections.
// 
void connect() {
  char bank = 0;
  String tags_list;
  
  while (!client.connected())
  {
    Serial.printf("\r\nNot Connected to WiFi and/or MQTT server\r\n");
    // Check WIFI Session status
    status = WiFi.status();
    if ( status != WL_CONNECTED)
    {
        WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
        WiFi.mode(WIFI_STA);

        Serial.printf("\r\nConnecting to WiFi ");
        while (WiFi.status() != WL_CONNECTED)
        {
          delay(1000);
          Serial.printf(".");
        }
        ArduinoOTA.begin();
        
        Serial.printf("Connected\r\n");
        Serial.printf("     - SSID:        %s\r\n",WIFI_SSID);
        Serial.printf("     - MAC_ADDRESS: %s\r\n", WiFi.macAddress().c_str());
        Serial.printf("     - IP:          %s\r\n", WiFi.localIP().toString().c_str());
        Serial.printf("     - Netmask:     %s\r\n", WiFi.subnetMask().toString().c_str());
        Serial.printf("     - Gateway:     %s\r\n", WiFi.gatewayIP().toString().c_str());
        Serial.printf("     - OTA Service : Enabled\r\n");
     }

    // Check MQTT Session status.
    client.setServer(mqttServer, mqttPort);
    client.setCallback(callback);
    if (client.connect(WiFi.macAddress().c_str(), mqttUser, mqttPassword))
    {
      // Publish initial state on config variables.
      char to_publish[10];
      sprintf(to_publish,"%d",relay_mode);
      client.publish(topic_relay_mode, to_publish);
      sprintf(to_publish,"%d",relay_pulse_duration);
      client.publish(topic_relay_pulse_duration, to_publish);
      client.publish(topic_relay_out,"0");
      client.publish(topic_relay_in,"0");
      client.publish(topic_first_boot,"0");
      client.publish(topic_reboot,"0");
      client.publish(topic_rfid_tags_in, "0");
      for (bank = 0; bank < RFID_BANKS; bank++)
      {
        if ( ((unsigned long)read_tag_in_eeprom(bank) != 0x00000000) || ((unsigned long)read_tag_in_eeprom(bank) != 0xFFFFFFFF) )
        {
          if( bank == 0)
          {
            sprintf(Buffer,"%lu",(unsigned long)read_tag_in_eeprom(bank));
          }else
          {
            sprintf(Buffer,"%s,%lu",Buffer,(unsigned long)read_tag_in_eeprom(bank));
          }
        }
      }
      client.publish(topic_rfid_tags_out, Buffer);

      // Subscribe input topic to get orders.
      client.subscribe(topic_relay_in);
      client.subscribe(topic_rfid_tags_in);
      client.subscribe(topic_relay_mode);
      client.subscribe(topic_relay_pulse_duration);
      client.subscribe(topic_first_boot);
      client.subscribe(topic_reboot);

      // Display in debug console MQTT Informations
      Serial.println("MQTT Server");
      Serial.print("     - Server:");
      Serial.println(mqttServer);
      Serial.print("     - Port: ");
      Serial.println(mqttPort);      
      Serial.print("     - Topic for input: ");
      Serial.println(topic_relay_in);
      Serial.print("     - Topic for output: ");
      Serial.println(topic_relay_out);

      // Publish Timers configuration.
      myTimer.publishTimerStates(client, WiFi.macAddress().c_str());
      myTimer.subscribeToTimerConfig(client, WiFi.macAddress().c_str());

      // Push Informations on the MQTT Server (System and WIFI Confinguration)
      sprintf(Buffer, "SSID,%s,MAC_Address,%s,IP,%s,Netmask,%s,Gateway,%s", WIFI_SSID, WiFi.macAddress().c_str(), WiFi.localIP().toString().c_str(), WiFi.subnetMask().toString().c_str(), WiFi.gatewayIP().toString().c_str());
      client.publish(topic_wifi_info, Buffer);
      sprintf(Buffer, "Firmware,%s,Heap,%d,Boot Vers,%d,CPU,%d Mhz",FIRMWARE_VERSION, system_get_free_heap_size(), system_get_boot_version(), system_get_cpu_freq());
      client.publish(topic_system_info, Buffer);      

    } 
    else
    {
      Serial.printf("[DISCONNECTED] %d: retrying in 5 seconds]", client.state());
      delay(5000);
    }
  }
}





// MQTT Callback.
void callback(char* topic, byte* payload, unsigned int length)
{
  int i=0;
  int j=0;
  int index;
  char bank = 0;
  unsigned long tag;
 
      //
      //Receive the message.
      String message = "";
      for (i = 0; i < length; i++)
        {
          message = message + (char)payload[i];
        }

      // Check if the topic is for timer configuration
      String topicStr = String(topic);
      if (topicStr.startsWith(String(topic_base) + WiFi.macAddress())) {
          int configPos = topicStr.indexOf("/timers_config/");
          if (configPos != -1) {
              int timerStartPos = configPos + strlen("/timers_config/");
              int nextSlashPos = topicStr.indexOf('/', timerStartPos);
              int timerNumber = topicStr.substring(timerStartPos, nextSlashPos).toInt();
              String parameter = topicStr.substring(nextSlashPos + 1);

              myTimer.processTimerConfigMessage(timerNumber, parameter, message);
              myTimer.publishTimerStates(client, WiFi.macAddress().c_str());
          }
      }

      //
      // Manage Relay's direct command.
      if ( strcmp(topic,topic_relay_in) == 0 )
      {
        if(message ==openString) {
          if(relay_status == 1)
          {
            toggle_relay();
          }
        }else if(message ==closeString)
        {
          if(relay_status == 0)
          {
            toggle_relay();
          }
        }
      }
      
      //
      //Manage RFID_TAGS list.
      if ( strcmp(topic,topic_rfid_tags_in) == 0 )
      {
        j=0;
        while( ((index=message.indexOf(",")) != -1) && (j < RFID_BANKS) )
        {
          String num = message.substring(0,index);
          message = message.substring(index+1,message.length());
          tag = strtoul(num.c_str(),NULL, 10);
          write_tag_in_eeprom(j, tag);
          j++;
        }
        while( j < RFID_BANKS )
        {
          write_tag_in_eeprom(j,0);
          j++;
        }
        EEPROM.commit();
        // Publish an updated list in MQTT.
        for (bank = 0; bank < RFID_BANKS; bank++)
        {
          if ( ((unsigned long)read_tag_in_eeprom(bank) != 0x00000000) || ((unsigned long)read_tag_in_eeprom(bank) != 0xFFFFFFFF) )
          {
            if( bank == 0)
            {
              sprintf(Buffer,"%lu",(unsigned long)read_tag_in_eeprom(bank));
            }else
            {
              sprintf(Buffer,"%s,%lu",Buffer,(unsigned long)read_tag_in_eeprom(bank));
            }
          }
        }
        sprintf(Buffer,"%s,",Buffer);
        client.publish(topic_rfid_tags_out, Buffer);     
      }
      
      //
      // Manage EEPROM Config for relay_mode
      if ( strcmp(topic,topic_relay_mode) == 0 )
      {
        EEPROM.write(RELAY_MODE, message.toInt());
        relay_mode = message.toInt();
        EEPROM.commit();
      }
      
      //
      // Manage EEPROM Config for pulse_duration.
      if ( strcmp(topic,topic_relay_pulse_duration) == 0 )
      {
        EEPROM.write(RELAY_PULSE_DURATION, message.toInt());
        relay_pulse_duration = message.toInt();
        EEPROM.commit();
      }
      
      //
      // Manage EEPROM Reset.
      if ( strcmp(topic,topic_first_boot) == 0 )
      {
        if( message.toInt() == 1 )
        {
          EEPROM.write(FIRST_BOOT,0xFF);
          EEPROM.commit();
          Serial.printf("\r\nrebooting...\r\n");
          ESP.restart();
        }
      }

      //
      // Manage Device Reboot.
      if ( strcmp(topic,topic_reboot) == 0 )
      {
        if( message.toInt() == 1 )
        {
          Serial.printf("\r\nrebooting...\r\n");
          ESP.restart();
        }
      }
}


bool isDST(unsigned long epoch) {
    TimeChangeRule CEST = {"CEST", Last, Sun, Mar, 2, 120}; // Central European Summer Time = UTC + 2 hours
    TimeChangeRule CET = {"CET ", Last, Sun, Oct, 3, 60};   // Central European Time = UTC + 1 hour

    Timezone tz(CEST, CET);
    time_t local = tz.toLocal(epoch);

    return tz.locIsDST(local);
}

void updateNTPClientOffset() {
    int timeZoneOffset = 3600; // GMT+1 for France
    if (isDST(timeClient.getEpochTime())) {
        timeZoneOffset = 7200; // GMT+2 for France during DST
    }
    timeClient.setTimeOffset(timeZoneOffset);
}

// Main programm.
void loop() {
  char tmp, i,j;
  char incomingByte = 0;
  static char RFID_Frame=0;
  static char RFID_TAG[12];
  static char RFID_index=0;

  //
  //Check Wifi & MQTT connectivity.
  if ( !client.connected() ) {
    connect();
  }
  // NTP Operations
  timeClient.update();
  updateNTPClientOffset();

  //Manage MQTT Messages
  client.loop();

  //Manage OTA Firmware Updates
  ArduinoOTA.handle();

  // Relay Pulse mode management.
  if (relay_mode == 2)
  {
    // Check that the time is > (now + X milliseconds).
    if (relay_status == 1)
    {
      if (Relay_NextExecutionTime < millis())
      {
        open_relay();
      }
    }
  }
  // Relay Disable mode management.
  if (relay_mode == 0)
  {
    // Check that the time is > (now + X milliseconds).
    if (relay_status == 1)
    {
      open_relay();
    }
  }

  // Regularly check timers, e.g., in the main loop
  myTimer.checkTimers(timeClient);

  //
  // Read Data on the serial Port (capture RFID Frames and display on console any other char).
  if (Serial.available() > 0)
  {
    // read the incoming byte:
    incomingByte = Serial.read();
    if (incomingByte == 0x02)
    {
      //RFID Header Detected
      RFID_Frame = 1;
    }
    else if (incomingByte == 0x03)
    {
      //RFID Footer Detected
      RFID_Frame = 0;
      RFID_index = 0;
      decode_tag(RFID_TAG);

    }
    else
    {
      //Any Other Char
      if (RFID_Frame == 1)
      {
          if (RFID_index < 12)
          {
              //Read and Store RFID Bytes
              RFID_TAG[RFID_index] = incomingByte;
              RFID_index++;
          }
          else
          {
            //More than 12 Bytes in the Frame
            Serial.printf("\r\nRFID Frame ERROR\r\n");
            RFID_Frame = 0;
            RFID_index = 0;
          }
      }
      else
      {
          //Loop any received caracter on the console.
          //HERE
      }
    }
  }  
}
