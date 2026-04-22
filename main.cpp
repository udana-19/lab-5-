#include "mbed.h"
#include <string.h>

//=====[Defines]===============================================================
#define NUMBER_OF_KEYS                 4
#define TIME_INCREMENT_MS             10
#define DEBOUNCE_KEY_TIME_MS          40
#define KEYPAD_NUMBER_OF_ROWS          4
#define KEYPAD_NUMBER_OF_COLS          4
#define EVENT_MAX_STORAGE              5    
#define EVENT_NAME_MAX_LENGTH         80
#define TEMP_MIN                    25.0    
#define TEMP_MAX                    37.0    
#define GAS_MAX                    800.0    
#define BLINK_INTERVAL_MS            200    

#define ON  1
#define OFF 0

//=====[Data Types]============================================================
typedef enum {
    MATRIX_KEYPAD_SCANNING,
    MATRIX_KEYPAD_DEBOUNCE,
    MATRIX_KEYPAD_KEY_HOLD_PRESSED
} matrixKeypadState_t;

typedef struct {
    time_t seconds;
    char typeOfEvent[EVENT_NAME_MAX_LENGTH];
} systemEvent_t;

//=====[Hardware Objects]======================================================
DigitalIn mq2(PE_12);            
DigitalOut alarmLed(LED1);       
DigitalOut incorrectCodeLed(LED3);
DigitalInOut sirenPin(PE_10);    
UnbufferedSerial uartUsb(USBTX, USBRX, 115200);
AnalogIn lm35(A1);               
AnalogIn pot(A0);                

DigitalOut keypadRowPins[KEYPAD_NUMBER_OF_ROWS] = {PB_3, PB_5, PC_7, PA_15};
DigitalIn keypadColPins[KEYPAD_NUMBER_OF_COLS]  = {PB_12, PB_13, PB_15, PC_6};

//=====[Global Variables]======================================================
bool alarmState = OFF;
bool readyToTrigger = true; 
char codeSequence[NUMBER_OF_KEYS] = { '1', '8', '0', '5' }; 
char keyPressed[NUMBER_OF_KEYS] = { '0', '0', '0', '0' };
int matrixKeypadCodeIndex = 0;

float tempThreshold = 30.0;
float gasThreshold = 400.0;
float currentTempC = 0.0;
int blinkCounter = 0;

int eventsIndex = 0;
systemEvent_t arrayOfStoredEvents[EVENT_MAX_STORAGE];

matrixKeypadState_t matrixKeypadState;
char matrixKeypadIndexToCharArray[] = {
    '1', '2', '3', 'A',
    '4', '5', '6', 'B',
    '7', '8', '9', 'C',
    '*', '0', '#', 'D'
};

//=====[Function Prototypes]===================================================
void inputsInit();
void updateThresholds();
void alarmTask();
void keypadTask();
void logEvent(const char* label);
void displayLog();
char matrixKeypadUpdate();
char matrixKeypadScan();

//=====[Main]==================================================================
int main() {
    inputsInit();
    set_time(1672531200); 
    uartUsb.write("--- System Initialized ---\r\n", 28);

    while (true) {
        updateThresholds();
        alarmTask();
        keypadTask();
        thread_sleep_for(TIME_INCREMENT_MS); 
    }
}

//=====[Implementation]========================================================

void inputsInit() {
    sirenPin.mode(OpenDrain);
    sirenPin.input(); 
    for(int i=0; i<KEYPAD_NUMBER_OF_COLS; i++) {
        keypadColPins[i].mode(PullUp);
    }
    matrixKeypadState = MATRIX_KEYPAD_SCANNING;
    alarmLed = OFF;
    incorrectCodeLed = OFF;
}

void updateThresholds() {
    static float lastPotValue = -1.0;
    float potValue = pot.read();

    // Only update and print if the knob has actually moved
    if (fabs(potValue - lastPotValue) > 0.01f) {
        tempThreshold = TEMP_MIN + (potValue * (TEMP_MAX - TEMP_MIN));
        gasThreshold = potValue * GAS_MAX;
        
        char buf[64];
        // Using integers for reliability in Serial printing
        int t = (int)tempThreshold;
        int g = (int)gasThreshold;
        sprintf(buf, "Thresholds -> Temp: %d C | Gas: %d ppm\r\n", t, g);
        uartUsb.write(buf, strlen(buf));
        
        lastPotValue = potValue;
    }
}

void alarmTask() {
    currentTempC = (lm35.read() * 3.3f) / 0.01f; 

    bool sensorsExceeded = (currentTempC > tempThreshold || mq2 == 0);

    if (sensorsExceeded && alarmState == OFF && readyToTrigger) {
        alarmState = ON;
        readyToTrigger = false; 
        uartUsb.write("\r\n!!! ALARM TRIGGERED !!!\r\n", 27);
        uartUsb.write("Enter 4-Digit Code to Deactivate\r\n", 34);
        logEvent("ALARM_TRIGGERED"); 
    }

    if (!sensorsExceeded && alarmState == OFF) {
        readyToTrigger = true;
    }

    if (alarmState == ON) {
        sirenPin.output();
        sirenPin = 0; 
        blinkCounter += TIME_INCREMENT_MS;
        if (blinkCounter >= BLINK_INTERVAL_MS) {
            alarmLed = !alarmLed;
            blinkCounter = 0;
        }
    } else {
        sirenPin.input(); 
        alarmLed = OFF;
        blinkCounter = 0;
    }
}

void keypadTask() {
    char key = matrixKeypadUpdate();
    if (key != '\0') {
        if (key == '#') {
            if (alarmState == ON && matrixKeypadCodeIndex == NUMBER_OF_KEYS) {
                bool match = true;
                for (int i=0; i<NUMBER_OF_KEYS; i++) {
                    if (keyPressed[i] != codeSequence[i]) match = false;
                }
                if (match) {
                    alarmState = OFF;
                    incorrectCodeLed = OFF;
                    uartUsb.write("\r\nCode Correct. Alarm OFF.\r\n", 28);
                } else {
                    incorrectCodeLed = ON;
                    uartUsb.write("\r\nIncorrect Code!\r\n", 19);
                }
                matrixKeypadCodeIndex = 0;
            } else {
                displayLog();
            }
        } else if (alarmState == ON) {
            if (matrixKeypadCodeIndex < NUMBER_OF_KEYS) {
                keyPressed[matrixKeypadCodeIndex] = key;
                matrixKeypadCodeIndex++;
                uartUsb.write("*", 1); 
            }
        }
    }
}

void logEvent(const char* label) {
    arrayOfStoredEvents[eventsIndex].seconds = time(NULL);
    
    // Convert to integers to ensure they print correctly every time
    int t = (int)currentTempC;
    int g = (int)gasThreshold;
    
    sprintf(arrayOfStoredEvents[eventsIndex].typeOfEvent, 
            "%s (T:%d C, G:%d ppm)", 
            label, t, g);
            
    eventsIndex = (eventsIndex + 1) % EVENT_MAX_STORAGE;
}

void displayLog() {
    uartUsb.write("\r\n--- Recent Events (Last 5) ---\r\n", 35);
    for (int i = 0; i < EVENT_MAX_STORAGE; i++) {
        if (arrayOfStoredEvents[i].seconds != 0) {
            char buffer[120];
            char* timeStr = ctime(&arrayOfStoredEvents[i].seconds);
            timeStr[strlen(timeStr)-1] = '\0'; // Remove newline

            sprintf(buffer, "[%d] %s | %s\r\n", 
                    i + 1, 
                    arrayOfStoredEvents[i].typeOfEvent, 
                    timeStr);
            uartUsb.write(buffer, strlen(buffer));
        }
    }
}

char matrixKeypadScan() {
    for(int r=0; r<KEYPAD_NUMBER_OF_ROWS; r++) {
        for(int i=0; i<KEYPAD_NUMBER_OF_ROWS; i++) keypadRowPins[i] = 1;
        keypadRowPins[r] = 0;
        for(int c=0; c<KEYPAD_NUMBER_OF_COLS; c++) {
            if(keypadColPins[c] == 0) return matrixKeypadIndexToCharArray[r*4 + c];
        }
    }
    return '\0';
}

char matrixKeypadUpdate() {
    static char lastKey = '\0';
    static int debounceTimer = 0;
    char detected = matrixKeypadScan();
    char released = '\0';

    switch(matrixKeypadState) {
        case MATRIX_KEYPAD_SCANNING:
            if(detected != '\0') {
                lastKey = detected;
                debounceTimer = 0;
                matrixKeypadState = MATRIX_KEYPAD_DEBOUNCE;
            }
            break;
        case MATRIX_KEYPAD_DEBOUNCE:
            if(debounceTimer >= DEBOUNCE_KEY_TIME_MS) {
                if(matrixKeypadScan() == lastKey) matrixKeypadState = MATRIX_KEYPAD_KEY_HOLD_PRESSED;
                else matrixKeypadState = MATRIX_KEYPAD_SCANNING;
            }
            debounceTimer += TIME_INCREMENT_MS;
            break;
        case MATRIX_KEYPAD_KEY_HOLD_PRESSED:
            if(matrixKeypadScan() != lastKey) {
                released = lastKey;
                matrixKeypadState = MATRIX_KEYPAD_SCANNING;
            }
            break;
    }
    return released;
}