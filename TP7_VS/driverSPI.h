#pragma once
#include <stdint.h>

enum port { PORTA = 0, PORTB = 1 };

#define OUTPUT         1
#define INPUT          2
#define INPUT_PULLUP   3


int pinModeSPI(port, 
            unsigned char numBit,
            unsigned char mode);
            
void digitalWriteSPI(port, 
                  unsigned char numBit,
                  unsigned int value);


void mcpWrite(uint8_t reg, uint8_t val);
uint8_t mcpRead(uint8_t reg);
void setBitInReg ( uint8_t reg , uint8_t bitNum );
void clearBitInReg ( uint8_t reg , uint8_t bitNum );
uint8_t readBits ( port p );
