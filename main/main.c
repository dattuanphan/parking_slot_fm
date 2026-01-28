/**
 * ESP32 Parking Gate Control System
 * 
 * Hệ thống điều khiển cổng bãi đỗ xe sử dụng ESP32:
 * - Đọc thẻ RFID qua 2 scanner RC522 (entry và exit)
 * - Giao tiếp với server qua MQTT
 * - Hiển thị thông tin trên LCD
 * - Điều khiển servo motor để mở/đóng cổng
 * - Đồng bộ thời gian qua SNTP
 */

#include <string.h>
#include <nvs_flash.h>
#include <esp_event.h>
#include <esp_netif.h>
#include <esp_wifi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/event_groups.h>
#include <esp_log.h>
#include "rc522.h"
#include "driver/rc522_spi.h"
#include "rc522_picc.h"
#include <mqtt_client.h>
#include <esp_timer.h>
#include <time.h>
#include <esp_sntp.h>
#include <driver/i2c.h>
#include "i2c-lcd.h"
#include <driver/ledc.h>

// Log tags cho các module
static const char *RFID_TAG = "rc522";
static const char *WIFI_TAG = "wifi";
static const char *MQTT_TAG = "mqtt";
static const char *TIME_TAG = "time";
static const char *LCD_TAG = "lcd";
static const char *SERVO_TAG = "servo";


// I2C configuration cho LCD
#define I2C_MASTER_SCL_IO GPIO_NUM_22
#define I2C_MASTER_SDA_IO GPIO_NUM_21
#define I2C_MASTER_NUM 0
#define I2C_MASTER_FREQ_HZ 400000

// WiFi configuration
#define WIFI_SSID "Behemoth"
#define WIFI_PASSWORD "12344678"
#define WIFI_MAX_RETRY 10

static EventGroupHandle_t wifi_event_group;
static int s_retry_num = 0;

#define WIFI_FAIL_BIT BIT0
#define WIFI_CONNECTED_BIT BIT1

#define MQTT_BROKER_URI "mqtt://103.126.162.37:1883"
#define MQTT_CLIENT_ID "esp32-parking-01"
#define MQTT_TOPIC_ENTRY "device/card-reader/entry"
#define MQTT_TOPIC_EXIT "device/card-reader/exit"
#define MQTT_SUB_TOPIC_ENTRY "device/check-rfid/entry"
#define MQTT_SUB_TOPIC_EXIT "device/check-rfid/exit"

static esp_mqtt_client_handle_t s_mqtt = NULL;
static bool s_mqtt_connected = false;
static esp_timer_handle_t servo_timer_1 = NULL;
static esp_timer_handle_t servo_timer_2 = NULL;

// RC522 RFID Scanner GPIO pins
// Scanner 1: Entry gate, Scanner 2: Exit gate
#define RC522_SPI_BUS_GPIO_MISO    (19)
#define RC522_SPI_BUS_GPIO_MOSI    (23)
#define RC522_SPI_BUS_GPIO_SCLK    (18)
#define RC522_SPI_SCANNER_GPIO_SDA_1 (5)  // CS pin cho scanner 1 (entry)
#define RC522_SCANNER_GPIO_RST     (-1)   // Soft reset, không dùng hardware reset
#define RC522_SPI_SCANNER_GPIO_SDA_2 (25) // CS pin cho scanner 2 (exit)

// Servo motor configuration
#define SERVO_GPIO_1 GPIO_NUM_2   // Servo cho cổng entry
#define SERVO_GPIO_2 GPIO_NUM_4    // Servo cho cổng exit
#define SERVO_FREQ_HZ 50          // Tần số PWM cho servo (50Hz chuẩn)
#define SERVO_MIN_PULSE_US 500    // Pulse width tối thiểu (0 độ)
#define SERVO_MAX_PULSE_US 2400   // Pulse width tối đa (180 độ)
#define SERVO_MIN_ANGLE 0.0f
#define SERVO_MAX_ANGLE 180.0f
#define SERVO_TIMER LEDC_TIMER_0
#define SERVO_MODE LEDC_LOW_SPEED_MODE
#define SERVO_RES_BITS LEDC_TIMER_16_BIT


/**
 * WiFi event handler
 * Xử lý các sự kiện WiFi: kết nối, ngắt kết nối, nhận IP
 */
static void wifi_event_handler(void *arg, esp_event_base_t event_base, int32_t event_id, void *data) {
    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    }
    else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) {
        if (s_retry_num < WIFI_MAX_RETRY) {
            esp_wifi_connect();
            s_retry_num++;
        }
        else {
            xEventGroupSetBits(wifi_event_group, WIFI_FAIL_BIT);
        }
    }
    else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
        s_retry_num = 0;
        xEventGroupSetBits(wifi_event_group, WIFI_CONNECTED_BIT);
    }
}

/**
 * Khởi tạo và kết nối WiFi
 * Chờ kết nối thành công hoặc thất bại trước khi tiếp tục
 */
static void wifi_init_start() {
    wifi_event_group = xEventGroupCreate();

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &wifi_event_handler, NULL));

    wifi_config_t wifi_config = {
        .sta = {
            .ssid = WIFI_SSID,
            .password = WIFI_PASSWORD,
            .threshold.authmode = WIFI_AUTH_WPA_WPA2_PSK,
        },
    };
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_config));
    ESP_ERROR_CHECK(esp_wifi_start());

    EventBits_t bits = xEventGroupWaitBits(wifi_event_group, WIFI_CONNECTED_BIT | WIFI_FAIL_BIT, pdFALSE, pdFALSE, portMAX_DELAY);
    if (bits & WIFI_CONNECTED_BIT) {
        ESP_LOGI(WIFI_TAG, "Connected to AP successfully!");
    }
    else {
        ESP_LOGI(WIFI_TAG, "Failed to connect to AP");
    }
}    

static void servo_open(uint8_t servo_index);
static void servo_close(uint8_t servo_index);
static void lcd_show_default(void);

/**
 * Callback timer để tự động đóng servo sau 10 giây
 * Được gọi khi timer hết hạn sau khi mở cổng
 */
static void servo_timer_callback(void* arg) {
    uint8_t servo_index = (uint8_t)(uintptr_t)arg;
    servo_close(servo_index);
    ESP_LOGI(SERVO_TAG, "Servo %d auto-closed after 10s", servo_index + 1);
}

/**
 * Parse JSON response từ MQTT server
 * Trích xuất các field: exit_code, gate, status, time từ JSON string
 * @return true nếu parse thành công (có exit_code), false nếu thất bại
 */
static bool parse_mqtt_response(const char *json_str, char *exit_code, size_t exit_code_len, char *gate, size_t gate_len, 
                                 char *status, size_t status_len, char *time_str, size_t time_len) {
    if (!json_str || !exit_code) return false;
    
    exit_code[0] = '\0';
    if (gate) gate[0] = '\0';
    if (status) status[0] = '\0';
    if (time_str) time_str[0] = '\0';
    
    if (exit_code_len > 0) {
        const char *exit_code_start = strstr(json_str, "\"exit_code\":\"");
        if (exit_code_start) {
            exit_code_start += 13;
            const char *exit_code_end = strchr(exit_code_start, '"');
            if (exit_code_end) {
                size_t len = exit_code_end - exit_code_start;
                if (len < exit_code_len) {
                    memcpy(exit_code, exit_code_start, len);
                    exit_code[len] = '\0';
                }
            }
        }
    }
    
    if (gate && gate_len > 0) {
        const char *gate_start = strstr(json_str, "\"gate\":\"");
        if (gate_start) {
            gate_start += 8;
            const char *gate_end = strchr(gate_start, '"');
            if (gate_end) {
                size_t len = gate_end - gate_start;
                if (len < gate_len) {
                    memcpy(gate, gate_start, len);
                    gate[len] = '\0';
                }
            }
        }
    }
    
    if (status && status_len > 0) {
        const char *status_start = strstr(json_str, "\"status\":\"");
        if (status_start) {
            status_start += 10;
            const char *status_end = strchr(status_start, '"');
            if (status_end) {
                size_t len = status_end - status_start;
                if (len < status_len) {
                    memcpy(status, status_start, len);
                    status[len] = '\0';
                }
            }
        }
    }
    
    if (time_str && time_len > 0) {
        const char *time_start = strstr(json_str, "\"time\":\"");
        if (time_start) {
            time_start += 8;
            const char *time_end = strchr(time_start, '"');
            if (time_end) {
                size_t len = time_end - time_start;
                if (len < time_len) {
                    memcpy(time_str, time_start, len);
                    time_str[len] = '\0';
                }
            }
        }
    }
    
    return (exit_code[0] != '\0');
}

/**
 * Hiển thị màn hình mặc định "PROCESSING.." trên LCD
 * Được gọi khi không có thẻ nào được quét hoặc sau khi xử lý xong
 */
static void lcd_show_default(void) {
    lcd_clear();
    lcd_put_cur(0, 0);
    lcd_send_string("PROCESSING..");
}

/**
 * Xử lý exit_code từ MQTT response và điều khiển LCD/servo
 * 
 * Exit codes:
 * - "-1": SERVER ERROR - hiển thị lỗi, không mở cổng
 * - "1": SUCCESS - hiển thị "WELCOME" (entry) hoặc "GOOD BYE" (exit), mở cổng 10s
 * - "2": INACTIVE CARD - chỉ hiển thị ở entry gate
 * - "3": NOT ENTRY YET - chỉ hiển thị ở exit gate
 * - "4": PLATE NOT MATCH - biển số không khớp
 * 
 * @param exit_code Mã trả về từ server
 * @param is_entry_topic true nếu là entry gate, false nếu là exit gate
 */
static void handle_exit_code(const char *exit_code, bool is_entry_topic) {
    uint8_t servo_index = is_entry_topic ? 0 : 1; // entry = servo 0, exit = servo 1
    
    lcd_clear();
    
    if (!exit_code || exit_code[0] == '\0') {
        ESP_LOGW(MQTT_TAG, "Empty exit_code");
        return;
    }
    
    if (strcmp(exit_code, "-1") == 0) {
        lcd_put_cur(0, 0);
        lcd_send_string("SERVER ERROR");
    } else if (strcmp(exit_code, "1") == 0) {
        lcd_put_cur(0, 0);
        if (is_entry_topic) {
            lcd_send_string("WELCOME");
        } else {
            lcd_send_string("GOOD BYE");
        }
        servo_open(servo_index);
        esp_timer_handle_t *timer = (servo_index == 0) ? &servo_timer_1 : &servo_timer_2;
        if (*timer) {
            esp_timer_stop(*timer);
            esp_timer_delete(*timer);
            *timer = NULL;
        }
        const esp_timer_create_args_t timer_args = {
            .callback = &servo_timer_callback,
            .arg = (void*)(uintptr_t)servo_index,
            .name = (servo_index == 0) ? "servo1_timer" : "servo2_timer"
        };
        esp_timer_create(&timer_args, timer);
        esp_timer_start_once(*timer, 10000000); // 10 giây = 10,000,000 microseconds
    } else if (strcmp(exit_code, "2") == 0) {
        if (is_entry_topic) {
            lcd_put_cur(0, 0);
            lcd_send_string("INACTIVE CARD");
        }
    } else if (strcmp(exit_code, "3") == 0) {
        if (!is_entry_topic) {
            lcd_put_cur(0, 0);
            lcd_send_string("NOT ENTRY YET");
        }
    } else if (strcmp(exit_code, "4") == 0) {
        lcd_put_cur(0, 0);
        lcd_send_string("PLATE NOT MATCH");
    } else {
        ESP_LOGW(MQTT_TAG, "Unknown exit_code: %s", exit_code);
    }
    
    vTaskDelay(pdMS_TO_TICKS(3000));
    lcd_show_default();
}

/**
 * MQTT event handler
 * Xử lý các sự kiện MQTT: kết nối, ngắt kết nối, nhận message
 */
static void mqtt_event_handler(void *handler_args, esp_event_base_t base, int32_t event_id, void *event_data) {
    esp_mqtt_event_handle_t event = (esp_mqtt_event_handle_t)event_data;
    switch (event_id) {
        case MQTT_EVENT_CONNECTED:
            s_mqtt_connected = true;
            ESP_LOGI(MQTT_TAG, "MQTT connected");
            {
                int msg_id_entry = esp_mqtt_client_subscribe(event->client, MQTT_SUB_TOPIC_ENTRY, 1);
                ESP_LOGI(MQTT_TAG, "Subscribed to %s, msg_id=%d", MQTT_SUB_TOPIC_ENTRY, msg_id_entry);
                int msg_id_exit = esp_mqtt_client_subscribe(event->client, MQTT_SUB_TOPIC_EXIT, 1);
                ESP_LOGI(MQTT_TAG, "Subscribed to %s, msg_id=%d", MQTT_SUB_TOPIC_EXIT, msg_id_exit);
            }
            break;
        case MQTT_EVENT_DISCONNECTED:
            s_mqtt_connected = false;
            ESP_LOGI(MQTT_TAG, "MQTT disconnected");
            break;
        case MQTT_EVENT_DATA:
        {
            const char *topic = event->topic;
            int topic_len = event->topic_len;
            const char *data = event->data;
            int data_len = event->data_len;

            char topic_buf[128];
            int copy_topic_len = topic_len < (int)sizeof(topic_buf) - 1 ? topic_len : (int)sizeof(topic_buf) - 1;
            memcpy(topic_buf, topic, copy_topic_len);
            topic_buf[copy_topic_len] = '\0';

            char payload_buf[256];
            int copy_data_len = data_len < (int)sizeof(payload_buf) - 1 ? data_len : (int)sizeof(payload_buf) - 1;
            memcpy(payload_buf, data, copy_data_len);
            payload_buf[copy_data_len] = '\0';

            ESP_LOGI(MQTT_TAG, "Received on %s: %s", topic_buf, payload_buf);

            bool is_entry_topic = (strcmp(topic_buf, MQTT_SUB_TOPIC_ENTRY) == 0);
            bool is_exit_topic = (strcmp(topic_buf, MQTT_SUB_TOPIC_EXIT) == 0);
            if (is_entry_topic || is_exit_topic) {
                char exit_code[16] = {0};
                char gate[16] = {0};
                char status[16] = {0};
                char time_str[32] = {0};
                
                if (parse_mqtt_response(payload_buf, exit_code, sizeof(exit_code), gate, sizeof(gate), 
                                       status, sizeof(status), time_str, sizeof(time_str))) {
                    ESP_LOGI(MQTT_TAG, "Parsed: exit_code=%s, gate=%s, status=%s, time=%s", 
                            exit_code, gate, status, time_str);
                    handle_exit_code(exit_code, is_entry_topic);
                } else {
                    ESP_LOGE(MQTT_TAG, "Failed to parse MQTT response");
                }
            }
        }
        default:
            break;
    }
}

/**
 * Khởi tạo và kết nối MQTT client
 * Subscribe vào các topic để nhận response từ server
 */
static void mqtt_start() {
    esp_mqtt_client_config_t mqtt_cfg = {
        .broker = {
            .address = {
                .uri = MQTT_BROKER_URI,
            },
        },
        .credentials = {
            .client_id = MQTT_CLIENT_ID,
            .username = "WeatherObservation",
            .authentication = {
                .password = "@123",
            },
        },
    };
    s_mqtt = esp_mqtt_client_init(&mqtt_cfg);
    esp_mqtt_client_register_event(s_mqtt, ESP_EVENT_ANY_ID, mqtt_event_handler, NULL);
    esp_mqtt_client_start(s_mqtt);
}

/**
 * Map RFID UID sang biển số xe (hardcode)
 * TODO: Nên lấy từ database hoặc EEPROM
 * 
 * @param rfid RFID UID string (lowercase)
 * @return Biển số xe tương ứng hoặc NULL nếu không tìm thấy
 */
static const char* get_plate_from_rfid(const char *rfid) {
    if (!rfid) return NULL;
    
    if (strcasecmp(rfid, "6f8cc2fb") == 0) {
        return "59-A199999";
    } else if (strcasecmp(rfid, "2b786587") == 0) {
        return "59-A188888";
    }
    
    return NULL;
}

/**
 * Publish RFID data lên MQTT server
 * Gửi thông tin thẻ RFID, gate, time và plate (nếu có) lên server
 * 
 * @param picc Thông tin thẻ RFID đã đọc được
 * @param gate "entry" hoặc "exit"
 * @param topic MQTT topic để publish
 */
static void mqtt_publish(const rc522_picc_t *picc, const char *gate, const char *topic) {
    if (!s_mqtt || !s_mqtt_connected || !picc || !topic) return;
    if (!gate) gate = "entry";

    char uid_str[RC522_PICC_UID_STR_BUFFER_SIZE_MAX] = {0};
    if (rc522_picc_uid_to_str(&picc->uid, uid_str, sizeof(uid_str)) != ESP_OK) return;

    // Loại bỏ khoảng trắng từ UID string
    char uid_clean[RC522_PICC_UID_STR_BUFFER_SIZE_MAX] = {0};
    int j = 0;
    for (int i = 0; uid_str[i] != '\0' && j < sizeof(uid_clean) - 1; i++) {
        if (uid_str[i] != ' ') {
            uid_clean[j++] = uid_str[i];
        }
    }
    uid_clean[j] = '\0';

    const char *plate = get_plate_from_rfid(uid_clean);

    time_t now = 0;
    struct tm timeinfo = {0};
    time(&now);
    localtime_r(&now, &timeinfo);

    char time_str[32];
    strftime(time_str, sizeof(time_str), "%Y-%m-%d %H:%M:%S", &timeinfo);

    char payload[192];
    if (plate) {
        int n = snprintf(payload, sizeof(payload), "{\"rfid\":\"%s\",\"time\":\"%s\",\"gate\":\"%s\",\"plate\":\"%s\"}", 
                        uid_clean, time_str, gate, plate);
        if (n > 0) {
            esp_mqtt_client_publish(s_mqtt, topic, payload, 0, 1, 0);
            ESP_LOGI(MQTT_TAG, "Published: %s", payload);
        }
    } else {
        int n = snprintf(payload, sizeof(payload), "{\"rfid\":\"%s\",\"time\":\"%s\",\"gate\":\"%s\",\"plate\":null}", 
                        uid_clean, time_str, gate);
        if (n > 0) {
            esp_mqtt_client_publish(s_mqtt, topic, payload, 0, 1, 0);
            ESP_LOGI(MQTT_TAG, "Published: %s", payload);
        }
    }
}

/**
 * Callback khi đồng bộ thời gian thành công
 */
static void time_sync_notification_cb(struct timeval *tv) {
    ESP_LOGI(TIME_TAG, "Time synchronized");
}

/**
 * Khởi tạo SNTP client để đồng bộ thời gian từ internet
 * Timezone: ICT-7 (GMT+7)
 */
static void initialize_sntp() {
    setenv("TZ", "ICT-7", 1);
    tzset();

    sntp_setoperatingmode(SNTP_OPMODE_POLL);
    sntp_setservername(0, "pool.ntp.org");
    sntp_set_time_sync_notification_cb(time_sync_notification_cb);
    sntp_init();

    int retry = 0;
    const int retry_count = 10;
    while (sntp_get_sync_status() == SNTP_SYNC_STATUS_RESET && ++retry <= retry_count) {
        ESP_LOGI(TIME_TAG, "Waiting for time synchronization... %d/%d", retry, retry_count);
        vTaskDelay(2000 / portTICK_PERIOD_MS);
    }
}

static rc522_spi_config_t scanner_1_config = {
    .host_id = SPI3_HOST,
    .bus_config = &(spi_bus_config_t){
        .miso_io_num = RC522_SPI_BUS_GPIO_MISO,
        .mosi_io_num = RC522_SPI_BUS_GPIO_MOSI,
        .sclk_io_num = RC522_SPI_BUS_GPIO_SCLK,
    },
    .dev_config = {
        .spics_io_num = RC522_SPI_SCANNER_GPIO_SDA_1,
    },
    .rst_io_num = RC522_SCANNER_GPIO_RST,
};

static rc522_spi_config_t scanner_2_config = {
    .host_id = SPI3_HOST,
    .dev_config = {
        .spics_io_num = RC522_SPI_SCANNER_GPIO_SDA_2,
    },
    .rst_io_num = RC522_SCANNER_GPIO_RST,
};

static rc522_driver_handle_t driver_1, driver_2;
static rc522_handle_t scanner_1, scanner_2;
static ledc_channel_t servo_channels[2] = {LEDC_CHANNEL_0, LEDC_CHANNEL_1};

static void servo_init(void);
static void servo_set_angle(uint8_t servo_index, float angle);
static uint32_t servo_pulse_to_duty(uint32_t pulse_us);

/**
 * Callback khi trạng thái thẻ RFID thay đổi
 * Xử lý khi thẻ được đưa vào hoặc rút ra khỏi scanner
 * Tự động publish lên MQTT khi phát hiện thẻ mới
 */
static void on_picc_state_changed(void *arg, esp_event_base_t base, int32_t event_id, void *data)
{
    rc522_handle_t scanner = (rc522_handle_t)arg;
    rc522_picc_state_changed_event_t *event = (rc522_picc_state_changed_event_t *)data;
    rc522_picc_t *picc = event->picc;

    // Xác định scanner nào (1 = entry, 2 = exit)
    uint8_t scanner_no = 1;
    if (scanner == scanner_2) {
        scanner_no = 2;
    } else if (scanner == scanner_1) {
        scanner_no = 1;
    } else {
        ESP_LOGW(RFID_TAG, "Unknown scanner handle: %p", scanner);
    }

    if (picc->state == RC522_PICC_STATE_ACTIVE) {
        ESP_LOGI(RFID_TAG, "Card detected on scanner #%d", scanner_no);
        rc522_picc_print(picc);
        const bool is_exit = (scanner_no == 2);
        const char *gate = is_exit ? "exit" : "entry";
        const char *topic = is_exit ? MQTT_TOPIC_EXIT : MQTT_TOPIC_ENTRY;
        mqtt_publish(picc, gate, topic);
    }
    else if (picc->state == RC522_PICC_STATE_IDLE && event->old_state >= RC522_PICC_STATE_ACTIVE) {
        ESP_LOGI(RFID_TAG, "Card has been removed from scanner #%d", scanner_no);
    }
}

/**
 * Khởi tạo I2C master để giao tiếp với LCD
 */
static esp_err_t i2c_master_init() {
    int i2c_master_port = I2C_MASTER_NUM;

    i2c_config_t conf = {
        .mode = I2C_MODE_MASTER,
        .sda_io_num = I2C_MASTER_SDA_IO,
        .scl_io_num = I2C_MASTER_SCL_IO,
        .sda_pullup_en = GPIO_PULLUP_ENABLE,
        .scl_pullup_en = GPIO_PULLUP_ENABLE,
        .master.clk_speed = I2C_MASTER_FREQ_HZ,
    };

    i2c_param_config(i2c_master_port, &conf);
    return i2c_driver_install(i2c_master_port, conf.mode, 0, 0, 0);
}

/**
 * Main function - Khởi tạo toàn bộ hệ thống
 * Thứ tự khởi tạo:
 * 1. NVS flash
 * 2. WiFi và kết nối internet
 * 3. SNTP để đồng bộ thời gian
 * 4. MQTT client
 * 5. I2C và LCD
 * 6. Servo motors
 * 7. RC522 RFID scanners
 */
void app_main()
{
    ESP_ERROR_CHECK(nvs_flash_init());
    wifi_init_start();
    initialize_sntp();
    mqtt_start();
    ESP_ERROR_CHECK(i2c_master_init());
    ESP_LOGI(LCD_TAG, "I2C master initialized");
    lcd_init();
    lcd_show_default();

    // Khởi tạo và đóng cổng ban đầu
    servo_init();
    servo_close(0);
    servo_close(1);

    // Khởi tạo 2 RC522 scanner (entry và exit)
    rc522_spi_create(&scanner_1_config, &driver_1);
    rc522_spi_create(&scanner_2_config, &driver_2);
    rc522_driver_install(driver_1);
    rc522_driver_install(driver_2);

    rc522_config_t scanner_1_cfg = {
        .driver = driver_1,
    };
    rc522_config_t scanner_2_cfg = {
        .driver = driver_2,
    };

    rc522_create(&scanner_1_cfg, &scanner_1);
    rc522_create(&scanner_2_cfg, &scanner_2);
    rc522_register_events(scanner_1, RC522_EVENT_PICC_STATE_CHANGED, on_picc_state_changed, scanner_1);
    rc522_register_events(scanner_2, RC522_EVENT_PICC_STATE_CHANGED, on_picc_state_changed, scanner_2);
    rc522_start(scanner_1);
    rc522_start(scanner_2);
}

/**
 * Khởi tạo LEDC timer và channels cho 2 servo motors
 */
static void servo_init(void)
{
    ledc_timer_config_t timer_conf = {
        .speed_mode = SERVO_MODE,
        .timer_num = SERVO_TIMER,
        .duty_resolution = SERVO_RES_BITS,
        .freq_hz = SERVO_FREQ_HZ,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    ESP_ERROR_CHECK(ledc_timer_config(&timer_conf));

    gpio_num_t servo_gpios[2] = {SERVO_GPIO_1, SERVO_GPIO_2};

    for (int i = 0; i < 2; ++i) {
        ledc_channel_config_t channel = {
            .speed_mode = SERVO_MODE,
            .channel = servo_channels[i],
            .timer_sel = SERVO_TIMER,
            .intr_type = LEDC_INTR_DISABLE,
            .gpio_num = servo_gpios[i],
            .duty = 0,
            .hpoint = 0,
        };
        ESP_ERROR_CHECK(ledc_channel_config(&channel));
    }
}

/**
 * Chuyển đổi pulse width (microseconds) sang duty cycle cho LEDC
 * 
 * @param pulse_us Pulse width tính bằng microseconds (500-2400)
 * @return Duty cycle value cho LEDC
 */
static uint32_t servo_pulse_to_duty(uint32_t pulse_us)
{
    const uint32_t max_duty = (1 << SERVO_RES_BITS) - 1;
    const uint32_t period_us = 1000000UL / SERVO_FREQ_HZ;
    return (pulse_us * max_duty) / period_us;
}

/**
 * Đặt góc cho servo motor
 * 
 * @param servo_index 0 = entry gate, 1 = exit gate
 * @param angle Góc từ 0-180 độ
 */
static void servo_set_angle(uint8_t servo_index, float angle)
{
    if (servo_index >= 2) {
        return;
    }
    // Giới hạn góc trong khoảng cho phép
    if (angle < SERVO_MIN_ANGLE) angle = SERVO_MIN_ANGLE;
    if (angle > SERVO_MAX_ANGLE) angle = SERVO_MAX_ANGLE;

    // Tính toán pulse width từ góc
    float ratio = (angle - SERVO_MIN_ANGLE) / (SERVO_MAX_ANGLE - SERVO_MIN_ANGLE);
    uint32_t pulse = SERVO_MIN_PULSE_US + (uint32_t)((SERVO_MAX_PULSE_US - SERVO_MIN_PULSE_US) * ratio);
    uint32_t duty = servo_pulse_to_duty(pulse);

    ESP_ERROR_CHECK(ledc_set_duty(SERVO_MODE, servo_channels[servo_index], duty));
    ESP_ERROR_CHECK(ledc_update_duty(SERVO_MODE, servo_channels[servo_index]));
}

// Góc mở và đóng cho từng servo (có thể khác nhau tùy lắp đặt)
static const float servo_open_angles[2] = {90.0f, 90.0f};   // Entry: 90°, Exit: 90°
static const float servo_close_angles[2] = {0.0f, 180.0f}; // Entry: 0°, Exit: 180°

/**
 * Mở cổng (servo ở góc mở)
 */
static void servo_open(uint8_t servo_index)
{
    if (servo_index >= 2) return;
    servo_set_angle(servo_index, servo_open_angles[servo_index]);
    ESP_LOGI(SERVO_TAG, "Servo %d opened (angle %.1f)", servo_index + 1, servo_open_angles[servo_index]);
}

/**
 * Đóng cổng (servo ở góc đóng)
 */
static void servo_close(uint8_t servo_index)
{
    if (servo_index >= 2) return;
    servo_set_angle(servo_index, servo_close_angles[servo_index]);
    ESP_LOGI(SERVO_TAG, "Servo %d closed (angle %.1f)", servo_index + 1, servo_close_angles[servo_index]);
}
