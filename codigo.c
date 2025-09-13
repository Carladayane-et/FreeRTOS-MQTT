#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pico/stdlib.h"
#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"
#include "hardware/pwm.h"
#include "hardware/clocks.h"
#include "hardware/adc.h"
#include "hardware/i2c.h"
#include "ssd1306.h"
#include "mqtt.h"
#include "wifi.h"
#include "lwip/ip_addr.h"
#include "lwip/dns.h"

//  Confiurações wi-fi e MQTT
#define WIFI_SSID       "carlamovel"
#define WIFI_PASS       "qtxv1311"

#define MQTT_BROKER_URL "mqtt.iot.natal.br"
#define MQTT_USER       "desafio10"
#define MQTT_PASS       "desafio10.laica"
#define MQTT_CLIENT_ID  "bitdoglab_teste"

const char *TOPICO_TEMP = "ha/desafio10/carla.alves/temp";
const char *TOPICO_JOY  = "ha/desafio10/carla.alves/joy";

//pinos usados
const uint LED_B = 12; // LED azul
const uint LED_G = 11; // LED verde
const uint EIXO_X = 26; 
const uint EIXO_Y = 27;
const uint I2C_SDA = 14;
const uint I2C_SCL = 15;

//váriáveis globais
uint16_t valorX, valorY;
char posicaoJoy[10] = " ";
char posicaoAnterior[10] = " ";
float temperatura = 0.0f;
char msg_temp[64], msg_joy[64], texto_log[200];
bool led_verde_ativo = false;

uint8_t ssd[ssd1306_buffer_length];
struct render_area frame_area = {
    .start_column = 0,
    .end_column = ssd1306_width - 1,
    .start_page = 0,
    .end_page = ssd1306_n_pages - 1
};

SemaphoreHandle_t xMutexDisplay; // Mutex para proteger o acesso ao display OLED

// Inicialização do I2C e ADC
void setup() {
    stdio_init_all(); 
    adc_init();
    gpio_init(LED_B); 
    gpio_set_dir(LED_B, GPIO_OUT);
    gpio_init(LED_G);
    gpio_set_dir(LED_G, GPIO_OUT);

    adc_gpio_init(4);
    adc_gpio_init(EIXO_X);
    adc_gpio_init(EIXO_Y);
    adc_set_temp_sensor_enabled(true); // Habilita o sensor de temperatura

    i2c_init(i2c1, ssd1306_i2c_clock * 1000);
    gpio_set_function(I2C_SDA, GPIO_FUNC_I2C);
    gpio_set_function(I2C_SCL, GPIO_FUNC_I2C);
    gpio_pull_up(I2C_SDA);
    gpio_pull_up(I2C_SCL);

    ssd1306_init();
    calculate_render_area_buffer_length(&frame_area);
    memset(ssd, 0, ssd1306_buffer_length);
    render_on_display(ssd, &frame_area);

    xMutexDisplay = xSemaphoreCreateMutex(); // Cria o mutex para proteger o acesso ao display OLED
}

// Função para piscar o LED verde quando a temperatura ou posição do joystick forem publicadas
void LedVerde() {
    led_verde_ativo = true; // Indica que o LED verde está ativo
    gpio_put(LED_B, 0);
    gpio_put(LED_G, 1);
    sleep_ms(350); // Mantém o LED verde aceso por 350ms
    gpio_put(LED_G, 0);
    led_verde_ativo = false; // Reseta o estado do LED verde
}

// Display OLED -- atualiza o display com as informações de temperatura e joystick
void displayOLED() {
    if (xSemaphoreTake(xMutexDisplay, portMAX_DELAY)) {
        memset(ssd, 0, ssd1306_buffer_length);

        char tempStr[30];
        char joyStr[30];

        sprintf(tempStr, "Temperatura: %d", (int)temperatura); // Formata a temperatura sem casas decimais
        sprintf(joyStr, "Joy: %s", posicaoJoy);

        ssd1306_draw_string(ssd, 0, 10, tempStr); // Desenha a temperatura no OLED
        ssd1306_draw_string(ssd, 0, 30, joyStr); // Desenha a posição do joystick no OLED

        render_on_display(ssd, &frame_area); 
        xSemaphoreGive(xMutexDisplay); // Libera o mutex após atualizar o display
    }
}

// Pisca o LED azul periodicamente
// Esta tarefa é usada para indicar que o sistema está ativo
void vBlinkTask(void *pvParameters) {
    while (true) {
        if (!led_verde_ativo) { // Pisca o LED azul apenas se o LED verde não estiver ativo
            gpio_put(LED_B, 1);
            vTaskDelay(pdMS_TO_TICKS(50));
            gpio_put(LED_B, 0);
        }
        vTaskDelay(pdMS_TO_TICKS(900));
    }
}

// A temperatura é lida a cada 30 segundos e publicada no tópico MQTT
void vTemperaturaTask(void *pvParameters) {
    while (true) {
        adc_select_input(4);
        uint16_t leitura = adc_read();
        const float fator = 3.3f / (1 << 12);
        float tensao = leitura * fator;
        temperatura = 27.0f - (tensao - 0.706f) / 0.001721f; // Conversão da tensão para temperatura

        sprintf(msg_temp, "%d", (int)temperatura); // Formata a temperatura sem casas decimais
        mqtt_comm_publish(TOPICO_TEMP, (const uint8_t *)msg_temp, strlen(msg_temp)); // com retenção
        LedVerde(); // Pisca o LED verde para indicar que a temperatura foi publicada
        printf("Temperatura: %.2f °C\n", temperatura);
        displayOLED(); // Atualiza o OLED com a nova temperatura
        vTaskDelay(pdMS_TO_TICKS(30000));
    }
}

// Tarefa para ler a posição do joystick e publicar 
void vJoyTask(void *pvParameters) {

    while (true) {
        // Lê os valores dos eixos X e Y do joystick
        adc_select_input(0);
        valorX = adc_read();
        adc_select_input(1);
        valorY = adc_read();

        // Detecta a direção com base nos valores dos eixos
        if (valorY > 2800 && valorX > 1000 && valorX < 3000) {
            strcpy(posicaoJoy, "direita");
        } else if (valorY < 1200 && valorX > 1000 && valorX < 3000) {
            strcpy(posicaoJoy, "esquerda");
        } else if (valorX > 2800 && valorY > 1000 && valorY < 3000) {
            strcpy(posicaoJoy, "cima");
        } else if (valorX < 1200 && valorY > 1000 && valorY < 3000) {
            strcpy(posicaoJoy, "baixo");
        } 

        // Publica apenas se a direção mudou
        if (strcmp(posicaoJoy, posicaoAnterior) != 0) {
            sprintf(msg_joy, "%s", posicaoJoy);
            mqtt_comm_publish(TOPICO_JOY, (const uint8_t *)msg_joy, strlen(msg_joy)); 
            LedVerde(); // Indica publicação bem-sucedida
            strcpy(posicaoAnterior, posicaoJoy); // Atualiza a última direção
            displayOLED(); // Atualiza o display
        }

        vTaskDelay(pdMS_TO_TICKS(300)); // Aguarda 300ms antes da próxima leitura
    }
}

int main() {
    setup();
    // Inicializa e conecta ao Wi-Fi
    printf("Iniciando Wi-Fi...\n");
    init_wifi(texto_log);
    printf("%s\n", texto_log);

    connect_to_wifi(WIFI_SSID, WIFI_PASS, texto_log);
    printf("%s\n", texto_log);

    while (!is_connected()) {
        printf("Aguardando conexão Wi-Fi...\n");
        sleep_ms(1000);
    }
    printf("Wi-Fi conectado!\n");
     
    // Resolve o IP do broker via DNS
    ip_addr_t broker_ip;
    err_t err = dns_gethostbyname(MQTT_BROKER_URL, &broker_ip, NULL, NULL);
    if (err != ERR_OK) {
        while (dns_gethostbyname(MQTT_BROKER_URL, &broker_ip, NULL, NULL) != ERR_OK) {
            printf("Resolvendo DNS do broker...\n");
            sleep_ms(500);
        }
    }
    printf("Broker IP: %s\n", ipaddr_ntoa(&broker_ip));
    
    // Configura conexão MQTT
    mqtt_setup(MQTT_CLIENT_ID, ipaddr_ntoa(&broker_ip), MQTT_USER, MQTT_PASS, texto_log);
    printf("%s\n", texto_log);

    while (!mqtt_is_connected()) {
        printf("Aguardando conexão MQTT...\n");
        sleep_ms(1000);
    }
    printf("MQTT conectado!\n");

    // cria as tarefas (pisca LED, temperatura, joystick)
    xTaskCreate(vBlinkTask, "Blink Task", 256, NULL, 1, NULL);
    xTaskCreate(vTemperaturaTask, "Temp Task", 512, NULL, 1, NULL);
    xTaskCreate(vJoyTask, "Joy Task", 512, NULL, 1, NULL);

    vTaskStartScheduler(); // inicia o FreeRTOS

    while (true) {} // nunca deve chegar aqui
    return 0;
}
