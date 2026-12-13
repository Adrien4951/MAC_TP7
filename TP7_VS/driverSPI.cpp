extern "C" {
#include "spi.h"
}
#include "driverSPI.h"

// MCP23S17 : opcode = 0b0100 A2 A1 A0 R/W
#define MCP_ADDR      0x00                        // A2..A0 = 0 (adresse matérielle)
#define MCP_OP_WRITE  (0x40 | (MCP_ADDR << 1))    // R/W = 0
#define MCP_OP_READ   (0x40 | (MCP_ADDR << 1) | 1) // R/W = 1

// Écrit 'val' dans le registre 'reg' du MCP
void mcpWrite(uint8_t reg, uint8_t val) {
  beginTransaction();          // CS = 0
  transfer8(MCP_OP_WRITE);     // opcode écriture
  transfer8(reg);              // adresse du registre
  transfer8(val);              // donnée
  endTransaction();            // attend fin (BSY) puis CS = 1
}
#define OUTPUT         1
#define INPUT          2
#define INPUT_PULLUP   3
int pinModeSPI(port p, uint8_t numBit, unsigned char mode)
{
    uint8_t registre_PULL  = 0x0C + p;
    uint8_t registreIO = p;
    if (mode == INPUT_PULLUP){
        setBitInReg(registre_PULL, numBit);
    }
    else clearBitInReg(registre_PULL, numBit);
    if (mode == OUTPUT){
        clearBitInReg(registreIO, numBit);
    }
    else 
        setBitInReg(registreIO, numBit);

    return 0;
}

void digitalWriteSPI(port p, unsigned char numBit, unsigned int value)
{
    uint8_t registre_PULL  = 0x12 + p;
    if(value)
    {
        setBitInReg(registre_PULL, numBit);
    }
    else 
    clearBitInReg(registre_PULL, numBit);
    return;
}

// Lit et retourne le contenu du registre 'reg' du MCP
uint8_t mcpRead(uint8_t reg) {
  uint8_t val;
  beginTransaction();          // CS = 0
  transfer8(MCP_OP_READ);      // opcode lecture
  transfer8(reg);              // adresse du registre
  val = transfer8(0x00);       // octet factice -> le MCP renvoie la donnée sur MISO
  endTransaction();            // CS = 1
  return val;
}
// Met à 1 le bit 'bitNum' du registre 'reg' du MCP
void setBitInReg(uint8_t reg, uint8_t bitNum)
{
    uint8_t val = mcpRead(reg);   
    mcpWrite(reg, val |= (1 << bitNum));
    return;          
}

// Met à 0 le bit 'bitNum' du registre 'reg' du MCP
void clearBitInReg(uint8_t reg, uint8_t bitNum)
{
    uint8_t val = mcpRead(reg);       
    mcpWrite(reg, val &= ~(1 << bitNum));
    return;         
}

uint8_t readBits ( port p )
{
    return mcpRead(0x12 + p);
}
