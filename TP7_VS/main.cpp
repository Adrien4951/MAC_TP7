
#include "stm32f3xx.h"
#include "Adafruit_GFX.h"
#include "Adafruit_ST7735.h"
#include "adc.h"
#include "tft.h"
#include "pinAccess.h"
#include "pwm.h"
#include "exti.h"
#include "spi.h"
#include "driverSPI.h"



void setup()
{
	// --- Ecran TFT : initialisation et message d'accueil sur la ligne 1 ---
	Tft.setup();
	Tft.setTextCursor(4, 1); //col,line
	Tft.print("Hello World! ");

	// --- Configuration des broches ---
	// PB0 en fonction alternative n°2 (AF2) = sortie TIM3_CH3 -> signal PWM du servo
	pinAlt(GPIOB, 0, 2); //TIM3_CH3
	pinMode(GPIOA, 0, INPUT); //Encodeur A
	pinMode(GPIOA, 1, INPUT); //Encodeur B
	pinMode(GPIOA, 10, OUTPUT); //led
	pinMode(GPIOB, 1, INPUT_PULLUP);//bouton PB1
	// Configuration de TIM3 pour générer la PWM du servo (voir plus bas)
	//servoInit();


	// Initialisation du SPI1 (CS MCP sur PA11) - appel, pas déclaration
	setupSPI();
	Tft.setTextCursor(4, 3); //col,line
	Tft.print("IODIRA: ");
	Tft.print(mcpRead(0x00));

	for (uint8_t i = 0; i < 8; i++)
	{
		pinModeSPI(PORTA, i, OUTPUT);   // GPA0..GPA7 en sortie
		digitalWriteSPI(PORTA, 0, 1);          // première LED allumée
	}


	RCC->APB1ENR |= RCC_APB1ENR_TIM6EN;
	__asm("nop");
	//reset peripheral (mandatory!)
	RCC->APB1RSTR |= RCC_APB1RSTR_TIM6RST;
	RCC->APB1RSTR &= ~RCC_APB1RSTR_TIM6RST;
	__asm("nop");
	TIM6->PSC = 640-1; //tick@10us
	// UG : génère un événement de mise à jour pour charger immédiatement le prescaler
	TIM6->EGR = TIM_EGR_UG;
	TIM6->ARR = 10000-1; //counts 1000 ticks
	// Démarrage du compteur
	TIM6->CR1 |= TIM_CR1_CEN;



	// --- TIM7 : interruption périodique pour le mode automatique ---
	// Calcul : 64 MHz / 6400 = 10 kHz -> 1 tick = 100 us
	//          (le commentaire "tick@10us" ci-dessous est donc inexact)
	//          ARR = 500 ticks -> 500 x 100 us = 50 ms
	//          => TIM7_IRQHandler() est appelée 20 fois par seconde.
	// Activation de l'horloge de TIM7 (pas de reset du périphérique ici, contrairement à TIM6)
	RCC->APB1ENR |= RCC_APB1ENR_TIM7EN;
	__asm("nop");

	TIM7->PSC = 6400-1; //tick@10us
	// UG charge le prescaler. Comme UG met aussi le drapeau UIF à 1, on remet le
	// compteur et UIF à zéro pour éviter une interruption parasite au démarrage.
	TIM7->EGR = TIM_EGR_UG;
	TIM7->CNT = 0;
	TIM7->SR &= ~TIM_SR_UIF;
	TIM7->ARR = 500-1; //counts 1000 ticks
	TIM7-> CR1 |= TIM_CR1_CEN; //start timer

	// Autorise l'interruption de mise à jour (débordement) de TIM7 et l'active dans le NVIC
	TIM7->DIER |= TIM_DIER_UIE;
    NVIC_EnableIRQ(TIM7_IRQn);

	//-------------------Interruption external on PA0-----------//
	// Interruption sur front montant de PA0 (voie A de l'encodeur) -> EXTI0_IRQHandler().
	// attachInterrupt() configure SYSCFG/EXTI, démasque la ligne et active l'IRQ dans
	// le NVIC : la ligne suivante (démasquage de EXTI0) est donc redondante.
	//attachInterrupt(GPIOA, 0, RISING);
	//EXTI-> IMR |= EXTI_IMR_MR0 ;
	// Initialisation de l'ADC (potentiomètre) - sa lecture est commentée dans main()
	ADCInit();
}

volatile bool tick;

extern "C" void TIM7_IRQHandler()
{
	// "static" : la variable garde sa valeur d'un appel à l'autre (compteur d'attente)
  	tick = true;                         // pas de SPI ici
    TIM7->SR &= ~TIM_SR_UIF;
}


int main()
{
	setup();
	// Boucle infinie : un programme embarqué sans OS ne se termine jamais
	   uint8_t led = 8;
	while(1)
	{
		while (1)
{
    if (tick) {
        tick = false;
        digitalWriteSPI(PORTA, led, 0);           // éteint la LED courante

        if (readBits(PORTB) & (1 << 0))           // DIP switch 0 = 1 (pull-up, non appuyé)
            led = (led + 1) % 8;                  // sens 0 -> 7
        else
            led = (led == 0) ? 7 : led - 1;       // sens 7 -> 0

        digitalWriteSPI(PORTA, led, 1);           // allume la suivante
    }
}
	}
}

