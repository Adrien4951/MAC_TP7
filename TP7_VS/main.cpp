/*
 * ============================================================================
 *  LAB6 - Commande d'un servomoteur (STM32F303, coeur Cortex-M4 @ 64 MHz)
 * ============================================================================
 *  Matériel utilisé :
 *   - Ecran TFT ST7735 (lib Adafruit, objet global Tft)
 *   - Servomoteur piloté en PWM sur PB0 (TIM3, canal 3)
 *   - Encodeur rotatif incrémental : voie A sur PA0, voie B sur PA1
 *   - Bouton poussoir sur PB1 (pull-up interne -> lu à 0 quand il est appuyé)
 *   - LED sur PA10 (configurée mais non utilisée)
 *
 *  Timers utilisés :
 *   - TIM3 : génération du signal PWM du servo (période 20 ms = 50 Hz)
 *   - TIM6 : base de temps de 100 ms (configurée mais non exploitée ici)
 *   - TIM7 : interruption périodique toutes les 50 ms -> balayage automatique
 *
 *  Principe :
 *   La variable globale "rotate" (0..100) est la consigne de position du
 *   servo, en pourcentage de sa course. Elle est modifiée :
 *     - par l'encodeur (interruption EXTI0 sur front montant de PA0),
 *     - par TIM7 (attente de 5 s, puis balayage 0 -> 100, puis retour à 0).
 *   La boucle principale applique cette consigne au servo et l'affiche.
 * ============================================================================
 */

// En-têtes : registres du STM32F3, écran TFT, et bibliothèques du TP
// (ADC, accès aux broches GPIO, PWM, interruptions externes EXTI)
#include "stm32f3xx.h"
#include "Adafruit_GFX.h"
#include "Adafruit_ST7735.h"
#include "adc.h"
#include "tft.h"
#include "pinAccess.h"
#include "pwm.h"
#include "exti.h"


// Prototype : servoInit() est définie plus bas mais appelée dans setup()
void servoInit();

// ----------------------------------------------------------------------------
// setup() : initialisation de tous les périphériques (appelée une seule fois)
// ----------------------------------------------------------------------------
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
	servoInit();

		//input clock = 64MHz.
	// --- TIM6 : base de temps ---
	// Calcul : 64 MHz / 640 = 100 kHz -> 1 tick = 10 us
	//          ARR = 10000 ticks -> débordement toutes les 100 ms
	// Remarque : aucune interruption n'est activée sur TIM6 et il n'est relu nulle
	//            part : ce timer tourne mais n'est pas utilisé par le programme.
	// Activation de l'horloge de TIM6 (le nop laisse le temps à l'horloge de s'établir)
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
	attachInterrupt(GPIOA, 0, RISING);
	EXTI-> IMR |= EXTI_IMR_MR0 ;
	// Initialisation de l'ADC (potentiomètre) - sa lecture est commentée dans main()
	ADCInit();
}
// ----------------------------------------------------------------------------
// Consigne de position du servo, de 0 à 100 (%).
// "volatile" car elle est modifiée dans des interruptions (TIM7, EXTI0) et lue
// dans la boucle principale : le compilateur doit la relire en mémoire à chaque
// accès au lieu de la garder dans un registre.
// ----------------------------------------------------------------------------
volatile uint8_t rotate;

// ----------------------------------------------------------------------------
// Interruption TIM7 (toutes les 50 ms) : balayage automatique du servo.
// Fonctionnement :
//   1) rotate == 0 : on attend 100 interruptions (temps 0 -> 100) = 5 s
//   2) puis rotate augmente de 1 à chaque interruption jusqu'à 100 (~5 s)
//   3) arrivé à 100, rotate repasse à 0 et le cycle recommence.
// extern "C" : désactive la décoration de nom C++ pour que la fonction porte
// exactement le nom attendu par la table des vecteurs d'interruption.
// Remarque : ce handler s'exécute en permanence, quel que soit le mode choisi.
// ----------------------------------------------------------------------------
extern "C" void TIM7_IRQHandler()
{
	// "static" : la variable garde sa valeur d'un appel à l'autre (compteur d'attente)
	static int temps = 0;

	// Fin du balayage : retour en position 0
	if (rotate == 100){
		rotate = 0;
	}
	// Attente terminée (rotate à 0 et 5 s écoulées) OU balayage en cours : on avance d'un pas
	else if ((rotate == 0 && temps == 100) || rotate > 0)
	{
		rotate++;
		// Remise à zéro du compteur d'attente pour le prochain cycle
		if (temps == 100)
		{
			temps = 0;
		}
	}
	// rotate == 0 et attente pas encore terminée : on compte le temps
	else temps ++;

	TIM7->SR &= ~TIM_SR_UIF; //clear interrupt flag
}



// ----------------------------------------------------------------------------
// Interruption EXTI0 : front montant sur PA0 (voie A de l'encodeur).
// Au front montant de A, l'état de la voie B donne le sens de rotation :
//   - B = 1 -> rotation dans un sens   -> rotate + 1
//   - B = 0 -> rotation dans l'autre   -> rotate - 1
// ----------------------------------------------------------------------------
extern "C" void EXTI0_IRQHandler()
{
	if (digitalRead(GPIOA, 1) == 1) 
	{
		// Saturation haute. Remarque : à 100 le test "> 100" est faux, rotate peut
		// donc monter jusqu'à 101 (sans conséquence : servoSet() borne à 100).
		if (rotate > 100) rotate = 100;
		else
		rotate++;
	}
	else if (digitalRead(GPIOA, 1) == 0) 
	{
		// Saturation basse : évite le débordement de l'uint8_t (0 - 1 donnerait 255)
		if (rotate == 0) rotate = 0;
		else
		rotate--;
	}
	EXTI->PR |= EXTI_PR_PR0; //clear pending flag
}

// ----------------------------------------------------------------------------
// servoInit() : configuration de TIM3 pour piloter un servomoteur.
// Un servo standard attend une impulsion toutes les 20 ms (50 Hz) ; la largeur
// de cette impulsion (environ 1 ms à 2 ms) fixe la position angulaire.
//   - PSC = 64-1    -> 64 MHz / 64 = 1 MHz -> 1 tick = 1 us
//   - ARR = 20000-1 -> période de 20 000 us = 20 ms (50 Hz)
//   - CCR3          -> largeur de l'impulsion, directement en us
// ----------------------------------------------------------------------------
void servoInit ()
{
	// Activation de l'horloge de TIM3, puis reset du périphérique
	RCC->APB1ENR |= RCC_APB1ENR_TIM3EN;
	__asm("nop");

	RCC->APB1RSTR |= RCC_APB1RSTR_TIM3RST;
	RCC->APB1RSTR &= ~RCC_APB1RSTR_TIM3RST;
	__asm("nop");


	
	// Base de temps : 1 tick = 1 us, période de 20 ms, compteur remis à 0
	TIM3->PSC = 64-1;
	TIM3->EGR = TIM_EGR_UG;
	TIM3-> ARR = 20000-1;
	TIM3-> CNT = 0;

	// Canal 3 en mode PWM1 (sortie à 1 tant que CNT < CCR3), puis démarrage du timer
	PWMEnableChannel(TIM3, 3);
	TIM3->CR1 |= TIM_CR1_CEN;

	// Largeur initiale = 6000 us = 6 ms (le commentaire "0% duty cycle" est inexact).
	// Cette valeur sort de la plage usuelle d'un servo ; elle est remplacée dès le
	// premier appel à servoSet().
	TIM3->CCR3 = 6000-1; //initially 0% duty cycle
}

// ----------------------------------------------------------------------------
// servoSet() : positionne le servo à partir d'une consigne en % (0 à 100).
// La consigne est bornée puis convertie en largeur d'impulsion :
//   0   -> 1000 us (1 ms)  = une butée
//   100 -> 2000 us (2 ms)  = l'autre butée
// (le commentaire "map 0-100 to 6000-12000" ne correspond plus au calcul)
// ----------------------------------------------------------------------------
void servoSet (int setpoint ){
	// Saturation de la consigne dans l'intervalle [0 ; 100]
	if (setpoint < 0) setpoint = 0;
	if (setpoint > 100) setpoint = 100;

	TIM3->CCR3 = 1000 + (setpoint * 10); //map 0-100 to 6000-12000

	
}



// ----------------------------------------------------------------------------
// main() : programme principal
// (le commentaire d'origine ci-dessous date de la version avec potentiomètre ;
//  ici c'est la variable "rotate" qui est envoyée au servo et affichée)
// ----------------------------------------------------------------------------
//this is a simple application that uses the TFT display.
// => it first write a string in the top of the screen (in setup)
// => it writes the ADC value of the potentiometer in green, and
//    refreshes it each time the value differs more than 5.
int main()
{
	// Dernière valeur affichée (-1 pour forcer un premier affichage)
	static int prevPot = -1;
	// Initialisation des périphériques
	setup();
	// Boucle infinie : un programme embarqué sans OS ne se termine jamais
	while(1)
	{
		//potentiometer
		//int pot = ADCRead(); //12 bits -> 4096 -> 4 digits
		//update only we value changes significantly
		//-----------------Auto Mode---------//
		// mode = true : mode automatique / mode = false : mode manuel.
		// Attention : la variable est recréée à true à CHAQUE tour de boucle,
		// le mode "false" ne dure donc qu'un seul tour après un appui.
		// (pour mémoriser le mode, il faudrait la déclarer "static" ou hors de la boucle)
		static bool mode = true; 
		bool change;
		// Bouton PB1 appuyé (niveau 0 grâce au pull-up) : on attend le relâchement
		// (anti-rebond rudimentaire), puis on inverse le mode.
		if(digitalRead(GPIOB, 1)== 0){
			while(digitalRead(GPIOB, 1)== 0);
			mode = !mode; 
			change = true;
		}
		// Affichage du mode courant ("vrai" = auto, "faux" = manuel) sur la ligne 3
		
		if (mode && change == true){
			change = false;
			Tft.setTextCursor(8, 3); //col,line
			Tft.eraseText(13);
			Tft.print("MODE : Auto");
		}
		if (!mode && change == true)
		{
			change = false;
			Tft.setTextCursor(8, 3); //col,line
			Tft.eraseText(11);
			Tft.print("MODE : Manuel");
		}
	    





		// --- Application de la consigne selon le mode ---
		if(mode){
			// Mode auto : démasque la ligne EXTI10, puis envoie la consigne au servo.
			// Remarque : l'encodeur utilise la ligne EXTI0, pas EXTI10 : ce démasquage
			// (et le masquage du mode manuel) n'a donc aucun effet sur l'encodeur.
			EXTI->IMR &= ~EXTI_IMR_MR0;
	TIM7->CR1 |=  TIM_CR1_CEN;
			//servoSet(rotate);
		}
		else {
			// Mode manuel : masque la ligne EXTI10 (même remarque que ci-dessus)
			TIM7->CR1 &= ~TIM_CR1_CEN;
	EXTI->IMR |=  EXTI_IMR_MR0;
			// Mise à jour uniquement si la consigne a varié de plus de 2 depuis le dernier
			// affichage (évite de rafraîchir l'écran en permanence)
			
		}

		if(abs(prevPot - rotate) > 1)
			{
				// Envoi de la consigne au servo (rotate est déjà entre 0 et 100,
				// le commentaire "map 0-4095" date de la version potentiomètre)
				servoSet(rotate); //map 0-4095 to 0-100
				//set cursor centered on line 4.
				Tft.setTextCursor(Tft.getTextWidth()/2-2,4);
				Tft.eraseText(4);	//remove previous value (4 digits)
				// Affichage de la nouvelle valeur puis mémorisation
				Tft.print(rotate);
				prevPot = rotate;
			}

		//-----------------Manuel Mode---------
		// Ancienne version du mode manuel, conservée en commentaire (non compilée).
		// La ligne "c //map ..." ne compilerait pas si on la décommentait telle quelle.
		/*if(abs(prevPot - rotate) > 2)
		{
			c //map 0-4095 to 0-100
			//set cursor centered on line 4.
			Tft.setTextCursor(Tft.getTextWidth()/2-2,4);
			Tft.eraseText(4);	//remove previous value (4 digits)
			Tft.print(rotate);
			prevPot = rotate;
		}*/
	}
}

