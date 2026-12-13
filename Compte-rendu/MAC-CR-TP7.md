# Compte-Rendu de TP7 - Pilote pour l'extenseur d'E/S MCP23S17 (Interface SPI)

**Auteur :** Léni Landais & Adrien Michel--Jeannin - SEC1

#### **Question 1 :** _Write the two low level functions to access to a remote registers. Check your configuration with the logic analyzer, and use the SPI protocol decoder. You can also check by writing to a register (IODIRA for example), then reading the value previously written._

Pour éviter un conflit avec les macros `GPIOA` et `GPIOB` de `stm32f303x8.h`, j'ai préfixé les registres du MCP23S17 par `MCP_` :

```c
enum reg {
	MCP_IODIRA = 0x00, // direction : 1 = entrée, 0 = sortie
	MCP_IODIRB = 0x01,
	MCP_IOPOLA = 0x02,
	MCP_GPPUA  = 0x0C,
	MCP_GPPUB  = 0x0D,
	MCP_GPIOA  = 0x12,
	MCP_GPIOB  = 0x13
};
```

Une trame fait 3 octets : l'opcode (`0x40` en écriture, `0x41` en lecture car `A2 = A1 = A0 = 0`), l'adresse du registre puis la donnée. En lecture, on envoie `0x00` pour récupérer la réponse du MCP23S17 :

```c
// Opcodes SPI du MCP23S17 (A2=A1=A0=0)
#define MCP_OPCODE_WRITE 0x40
#define MCP_OPCODE_READ  0x41

void setupMCP23S17(void)
{
	setupSPI();
}

// Écrire un octet dans un registre du MCP23S17
void writeReg(uint8_t reg, uint8_t val)
{
	// 1. Démarrer la transaction SPI (CS = 0)
	beginTransaction();

	// 2. Envoyer les 3 octets : opcode écriture, adresse du registre, valeur
	transfer8(0x40);
	transfer8(reg);
	transfer8(val);

	// 3. Terminer la transaction SPI (CS = 1)
	endTransaction();
}

// Lire un octet depuis un registre du MCP23S17
uint8_t readReg(uint8_t reg)
{
	// 1. Démarrer la transaction SPI (CS = 0)
	beginTransaction();
	
	// 2. Envoyer opcode lecture, adresse du registre, puis un octet fictif (0x00)
	transfer8(0x41);
	transfer8(reg);
	uint8_t readvalue = transfer8(0X00); // envoie du dumb byte 
	
	// 3. Terminer la transaction SPI (CS = 1)
	endTransaction();

	// 4. Retourner l'octet lu
	return readvalue;
}
```

**Test à l'analyseur logique :** l'analyseur échantillonne à 8 MHz, ce qui ne suffit pas pour un SCK à 8 MHz. Comme le propose le sujet, on a donc ralenti le SPI dans `lib/spi.c` :

```c
SPI1->CR1 = SPI_CR1_BR_1 |   // fPCLK/8 => 8MHz (max 10MHz)
            SPI_CR1_BR_2 |   // fPCLK/128 => 0.5MHz (tmp)
            SPI_CR1_MSTR;    // master mode
```

- `BR = 110` : $\dfrac{64\text{ MHz}}{128} = 0{,}5\text{ MHz}$, soit une période SCK de $2\ \mu s$.

![Trame SPI de lecture du registre GPIOB du MCP23S17](./Q1.jpeg)

Voies : D0 = SCK, D1 = MOSI, D2 = MISO, D3 = CS du MCP (PA11). La trame capturée est un `readReg(MCP_GPIOB)`, appelé par `mcpReadBits(PORTB)` dans la boucle du chenillard. Lecture bit à bit sur les fronts montants de SCK :

| Octet | MOSI | Rôle | MISO |
|---|---|---|---|
| 1 | `0100 0001` = `0x41` | opcode lecture (A2..A0 = 0, R/W = 1) | - |
| 2 | `0001 0011` = `0x13` | adresse du registre `GPIOB` | - |
| 3 | `0000 0000` = `0x00` | octet factice | `0000 0001` = `0x01` |

On retrouve bien les 3 octets de `readReg()`, encadrés par CS à 0. Le MCP répond `0x01` sur MISO pendant le 3ᵉ octet : GPB0 (DIP switch 0, en pull-up) vaut 1. CS reste à 0 pendant environ $50\ \mu s$ (de +183924 µs à +183974 µs).

**Remarque :** le décodeur SPI du logiciel affiche `81 04 4C 00`. Il n'a pas la voie CS : il compte 6 fronts de SCK situés avant la trame et ses octets sont donc décalés. En recalant les bits, on retrouve `0x41 0x13 0x00`.

#### **Question 2 :** _Write these two functions to modify a single bit of a remote registers._

Pour modifier un seul bit sans écraser les autres, on lit d'abord le registre avec `readReg()`, on applique le masque sur `bitNum` puis on réécrit la valeur avec `writeReg()` :

```c
// Mettre à 1 un seul bit d'un registre
void setBitInReg(uint8_t reg, uint8_t bitNum)
{
    uint8_t value = readReg(reg);
    uint8_t mask = (uint8_t)(1U << bitNum);
    writeReg(reg, value | mask);
}

// Mettre à 0 un seul bit d'un registre
void clearBitInReg(uint8_t reg, uint8_t bitNum)
{
	uint8_t value = readReg(reg);
    uint8_t mask = (uint8_t)(1U << bitNum);
    writeReg(reg, value & (uint8_t)~mask);
}
```

#### **Question 3 :** _Define the functions of the output mode of the ports. This means:_
- `pinMode()` that configures a pin as output/input/input with pullup;
- `digitalWrite()` that controls a single pin:
```c
// high state if 'value' is different from 0
// low state if 'value' is 0.
void digitalWrite(port p,
                  unsigned char bitNum,
                  bool value);
```
_Note: the type bool it defined in c++. In C, you should use an `uint8_t`._

J'ai choisi l'interface en langage C avec les types définis dans `MCP23S17.h` :

```c
enum port   { PORTA = 0, PORTB = 1 };
enum mode   { MCP_OUTPUT = 0, MCP_INPUT = 1, MCP_INPUT_PULLUP = 2 };
enum itType { MCP_RISING, MCP_FALLING, MCP_BOTH };
```

En mode `MCP_INPUT`, on désactive aussi le bit dans `GPPU` afin d'éviter qu'un pull-up configuré avant ne reste actif :

```c
void mcpPinMode(enum port p, unsigned char bitNum, enum mode m)
{
	uint8_t directionReg;
	uint8_t pullupReg;

	if(p == PORTA){
		directionReg = MCP_IODIRA;
		pullupReg = MCP_GPPUA;
	}  
	else{
		directionReg = MCP_IODIRB; 
		pullupReg = MCP_GPPUB;
	} 

	switch (m) {
	case MCP_OUTPUT:
		clearBitInReg(directionReg, bitNum); // On mets à 0 le bit bitNum pour le configurer en sortie
		break;
	case MCP_INPUT:
		setBitInReg(directionReg, bitNum);	// On mets à 1 le bit bitNum pour le configurer en entrée
		clearBitInReg(pullupReg, bitNum);	// On mets à 0 le bit bitNum pour desactiver le mode pull_up
		break;
	case MCP_INPUT_PULLUP:
		setBitInReg(directionReg, bitNum); 	// On mets à 1 le bit bitNum pour le configurer en entrée
		setBitInReg(pullupReg, bitNum);		// On mets à 1 le bit bitNum pour activer le mode pull_up
		break;
	}
}

void mcpDigitalWrite(enum port p, unsigned char bitNum, uint8_t value){
	uint8_t directionReg = (p == PORTA) ? MCP_GPIOA : MCP_GPIOB; 
	
	if(value==1){
		setBitInReg(directionReg, bitNum);
	}
	else{
		clearBitInReg(directionReg, bitNum);
	}
}
```

#### **Question 4 :** _Write this single chaser, using your driver and a timer. Check the SPI communication using the logic analyzer. How long is a full transaction?_

J'ai créé une fonction `TimerInit()` pour configurer `TIM6` à `10 Hz` avec un tick de `1 ms`, puis j'ai configuré les 8 LEDs de `PORTA` en sortie et à `0` dans `setup()` :

```cpp
void TimerInit(){
    //input clock = 64MHz.
    RCC->APB1ENR |= RCC_APB1ENR_TIM6EN;
    __asm("nop");
    //reset peripheral (mandatory!)
    RCC->APB1RSTR |= RCC_APB1RSTR_TIM6RST;
    RCC->APB1RSTR &= ~RCC_APB1RSTR_TIM6RST;
    __asm("nop");
 
    TIM6->PSC = 64000-1;		//Tick de 1ms
    TIM6->ARR = 100-1;			//T = 100 * 1ms = 100ms soit f=10Hz 
    TIM6->EGR=TIM_EGR_UG;       // Prise en compte du nouveau PSC
    TIM6->CNT=0;                // RAZ du compteur
    TIM6->SR &= ~TIM_SR_UIF;    // RAZ du flag UIF
    TIM6->CR1 |= TIM_CR1_CEN;   // Lancement du Timer 6
}

void setup(){

	Tft.setup();
	Tft.setTextCursor(4, 1); //col,line
	Tft.print("MCP23S17");

	setupMCP23S17();

	//Question 4 : chenillard
	TimerInit();

	for(int i=0; i<8; i++){
		mcpPinMode(PORTA, i, MCP_OUTPUT);
		mcpDigitalWrite(PORTA, i, 0);
	}
}
```

**Durée d'une transaction complète** (CS à 0 → 3 octets → CS à 1) : environ **$50\ \mu s$**, mesurées sur la capture de la Q1 avec le SPI à 0,5 MHz :

- $24\text{ bits} \times 2\ \mu s = 48\ \mu s$ d'horloge SCK ;
- plus environ $2\ \mu s$ entre la descente de CS et le premier front de SCK, et un petit temps logiciel entre deux octets (attente de `BSY` dans `transfer8()`).

Un pas du chenillard fait plusieurs transactions. `mcpDigitalWrite()` passe par `setBitInReg()` / `clearBitInReg()`, soit une lecture et une écriture (2 trames) :

| Pas du chenillard | Trames | Durée calculée (0,5 MHz) |
|---|---|---|
| Q4 : éteindre une LED + allumer la suivante | 2 + 2 = 4 | $4 \times 50 \approx 200\ \mu s$ |
| Q6 : idem + `mcpReadBits(PORTB)` | 4 + 1 = 5 | $5 \times 50 \approx 250\ \mu s$ |

C'est négligeable devant la période de 100 ms de `TIM6`. Avec le SPI remis à 8 MHz, les bits d'une trame ne prennent plus que $24 \times 0{,}125\ \mu s = 3\ \mu s$.

#### **Question 5 :** _write the input read function. We don't provide a digitalRead() but a function that reads the whole port:_
```c
//read the whole port.
uint8_t readBits(port p);
```

On sélectionne `MCP_GPIOA` ou `MCP_GPIOB` selon le port puis on lit les 8 bits avec `readReg()` :

```c
uint8_t mcpReadBits(enum port p){
	uint8_t directionReg = (p == PORTA) ? MCP_GPIOA : MCP_GPIOB; 
	return readReg(directionReg);
}
```

#### **Question 6 :** _update the application (chaser) so that Dip Switch 0 (MCP PORTB.0) defines the direction of the chaser. Note: The switch needs an input pullup configuration._

Ajout dans `setup()` :

```cpp
	mcpPinMode(PORTB, 0, MCP_INPUT_PULLUP);
```

Voici le `main()` :

```cpp
int main()
{
	setup();

	uint8_t bit = 0;

	while (1)
	{
		// Question 4-5-6 : Chenillard
		if (TIM6->SR & TIM_SR_UIF) {
			TIM6->SR &= ~TIM_SR_UIF;
			mcpDigitalWrite(PORTA, bit, 0);
			if(mcpReadBits(PORTB) & 0x01){
				bit=(bit+1)%8;
			}
			else{
				if(bit==0){
					bit=7;
				}
				else{
					bit--;
				}
			}
			mcpDigitalWrite(PORTA, bit, 1);
		}
	}
}
```
On applique le masque `& 0x01` sur `mcpReadBits(PORTB)` pour isoler l'état de `PORTB.0` et choisir le sens du chenillard.

