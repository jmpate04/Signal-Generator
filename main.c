/*
 * SignalGenerator.c
 * Group 8, ECE/CSE 412, Summer 2020
 * Created: 7/16/2020 4:30:54 PM
 * Author : Armin Konkic, Jenish Patel, Cristobal Short, Ethan Tracy
 */

#define F_CPU 16000000UL
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <util/delay.h>
#include <avr/interrupt.h>
#include <stdlib.h>

#define clk1 0x01 //TC2 prescaler macros
#define clk8 0x02
#define clk32 0x03
#define clk64 0x04
#define clk128 0x05
#define clk256 0x06
#define clk1024 0x07

//========================
// BEGIN GLOBAL VARIABLES
//------------------------
enum
{
	TOP = 0, //LCD display line macros
	BOTTOM = 1, //LCD display line macros
	MAIN = 1, //menu states
	FREQ = 2,
	DUTY = 3,
	PULS = 4,
};
const float DELAY = 1; //ms delay between LCD commands
static float frequency = 256.0; //Hz
static double period = 0.00390625; //seconds
static float pulseTime = 0.0; //seconds on, seconds off,
static float duty = 50.0; //% range[01,99]
char freqString[9]; //holds string representation of frequency
const char mainMenuOptions[3][17] = {"A:Freq    B:Duty", "C:Pulse D:Output"};
const char freqMenuOptions[3][17] = {"*:Put decimal . ", "D:Apply   #:Back"};
const char pulseAndDutyMenuOptions[3][17] = {"A:Off    *:Put .", "D:Apply   #:Back"};
const char keys[17] = "123A456B789C.0#D"; //list of keypad values
static uint8_t menuIterator = 0;
uint8_t menuState = MAIN;
//timer0 vars
static uint8_t TC0OverflowCount = 0;
static uint8_t FlagUpdateMenu = 0;
uint8_t userCursorPosition = 0; //holds the DDRAM address of the user's cursor
//timer2 vars
uint8_t onTicks = 0;
uint8_t offTicks = 0;
uint8_t outputHigh = 0;
uint8_t outputEnabled = 1;
//timer1 vars
uint16_t quarterSecondsPassed = 0;
uint8_t secondsPassed = 0;
//------------------------
// END GLOBAL VARIABLES
//========================


//========================
// BEGIN WAVEFORM CODE
//------------------------
void generateNewWaveform(void)
{
	//disable timer2
	TCCR2B = 0;
	TIMSK2 = 0;
	TIFR2 = 1; //clear interrupt flags
	outputHigh = 0;
	outputEnabled = 0;
	PORTB &= ~(1<<PORTB5);
	//figures out what prescaler would closely model the frequency
	// to get the most accurate duty cycle and frequency possible,
	// use the smallest possible prescaler.
	unsigned int prescaler = 256;
	if(frequency >= 62500.0)
	{
		TCCR2B = clk1;
		prescaler = 1;
	}
	else if (frequency >= 7812.5)
	{
		TCCR2B = clk8;
		prescaler = 8;
	}
	else if (frequency >= 1953.125)
	{
		TCCR2B = clk32;
		prescaler = 32;
	}
	else if (frequency >= 976.6)
	{
		TCCR2B = clk64;
		prescaler = 64;
	}
	else if (frequency >= 488.3)
	{
		TCCR2B = clk128;
		prescaler = 128;
	}
	else if (frequency >= 244.2)
	{
		TCCR2B = clk256;
		prescaler = 256;
	}
	else if(frequency >= 61.1)
	{
		TCCR2B = clk1024;
		prescaler = 1024;
	}
	else
	{
		//slowclock mode, future versions will support frequencies < 61 Hz
		TCCR2B = clk1024;
	}

	//next calculate period
	period = 1.0/frequency;
	double tickLength = (double)(prescaler)/F_CPU;
	uint8_t periodInTicks = (uint8_t)(period/tickLength);

	//next calculate on and off time from duty cycle
	offTicks = periodInTicks - (uint8_t)(periodInTicks*(duty/100.0));
	onTicks = periodInTicks-offTicks;

	//then set onTicks and offTicks as an offset below the maximum value of TCNT2
	offTicks = 0xFF - offTicks;
	onTicks = 0xFF - onTicks;

	//set new clock state
	TCNT2 = offTicks;
	TIMSK2 = 0x1; //enable OVF2 interrupt
	TIFR2 = 1; //clear flags
	outputEnabled = 1;
}

void toggleWaveformOutput(void)
{
	outputEnabled = !outputEnabled;
	if(!outputEnabled)
	{
		TIMSK2 = 0;
		PORTB &= ~(1<<PORTB5);
		outputHigh = 0;
	}
	else
	{
		TIMSK2 = 1;
	}
}
//------------------------
// END WAVEFORM CODE
//========================


//========================
// BEGIN LCD CODE
//------------------------
void LCDCommand(uint8_t command)
{
	PORTD = command; //write the 8-bit value to LCD_DataBus
	PORTB |= 0x4; //Enable read/write, expect an instruction code, being written to LCD
	_delay_ms(DELAY); //wait for LCD
	PORTB &= ~(0x4); //End command write
	_delay_ms(DELAY); //wait for LCD
}

void LCDClear(void)
{
	LCDCommand(0x1);
}

void LCDClearLine(uint8_t lineNumber)
{
	uint8_t cursorPosition = 128 + 40*lineNumber;
	LCDCommand(cursorPosition); //set cursor position (DDRAM address)
	PORTD = 0b00010000; //write blank character to LCD_DataBus
	for(int i = 0; i < 16; i++)
	{
		PORTB |= 0x6; //Enable read/write, expect character data, being written
		_delay_ms(DELAY); //wait for LCD
		PORTB &= ~(0x6); //End data write
		_delay_ms(DELAY); //wait for LCD
	}
}

void LCDPrintChar(const char symbol, uint8_t lineNumber, uint8_t horizontalOffset)
{
	//allows printing characters that are not ASCII
	uint8_t cursorPosition = 128 + 40*lineNumber + horizontalOffset;
	LCDCommand(cursorPosition); //set cursor position (DDRAM address)
	PORTD = symbol; //write character to LCD_DataBus
	PORTB |= 0x6; //Enable read/write, expect character data, being written
	_delay_ms(DELAY); //wait for LCD
	PORTB &= ~(0x6); //End data write
	_delay_ms(DELAY); //wait for LCD
}

void LCDPrintStr(const char* string, uint8_t lineNumber, uint8_t horizontalOffset)
{
	//starts printing to the LCD at a specific location on the screen
	//string: must be a string that is at most, 16 characters long, not including '\0'.
	//lineNumber: TOP or BOTTOM
	//horizontalOffset: integer from 0 to 15
	uint8_t cursorPosition = 128 + 40*lineNumber + horizontalOffset;
	LCDCommand(cursorPosition); //set cursor position (DDRAM address)

	//step through the string and write each char to the LCD.
	while(*string != '\0')
	{
		PORTD = *string++; //write character to LCD_DataBus
		PORTB |= 0x6; //Enable read/write, expect character data, being written
		_delay_ms(DELAY); //wait for LCD
		PORTB &= ~(0x6); //End data write
		_delay_ms(DELAY); //wait for LCD
	}
}

void LCDPrintln(const char* string, uint8_t lineNumber)
{
	//clears the chosen line and prints to LCD starting at the start of the line
	//lineNumber: TOP or BOTTOM
	uint8_t cursorPosition =  128 + 40*lineNumber;
	LCDCommand(cursorPosition); //set cursor position (DDRAM address)

	//step through the string and write each char to the LCD.
	uint8_t charsWritten = 0;
	while(*string != '\0')
	{
		charsWritten++;
		PORTD = *string++; //write character to LCD_DataBus
		PORTB |= 0x6; //Enable read/write, expect character data, being written
		_delay_ms(DELAY); //wait for LCD
		PORTB &= ~(0x6); //End data write
		_delay_ms(DELAY); //wait for LCD
	}
	while(charsWritten < 16)
	{
		charsWritten++;
		PORTD = ' ';
		PORTB |= 0x6; //Enable read/write, expect character data, being written
		_delay_ms(DELAY); //wait for LCD
		PORTB &= ~(0x6); //End data write
		_delay_ms(DELAY); //wait for LCD
	}
}

void updateFreqString(void)
{
	//determine SI unit prefix and 4 digit representation
	double tempFrequency = 0.0;
	if(frequency > 1000000.0)
	{
		//Megahertz
		tempFrequency = frequency/1000000.0;
		sprintf(freqString, "%3.1fMHz", tempFrequency);
	}
	else if (frequency > 1000.0)
	{
		//kilohertz
		tempFrequency = frequency/1000.0;
		sprintf(freqString, "%3.1fkHz", tempFrequency);
	}
	else if (frequency >= 1.0)
	{
		//hertz
		sprintf(freqString, "%3.1f Hz", frequency);
	}
	else
	{
		//millihertz
		tempFrequency = frequency*1000;
		sprintf(freqString, "%3.1fmHz", tempFrequency);
	}
}

void LCDMainMenu(void)
{
	menuState = MAIN;
	menuIterator = 0;
	updateFreqString();
	char menuString[17];
	sprintf(menuString," %s %02.0f%% %1.0fs", freqString, duty, pulseTime);
	LCDPrintln(menuString, TOP);
	LCDPrintStr(mainMenuOptions[menuIterator], BOTTOM,0);
}

void LCDFreqMenu(void)
{
	menuState = FREQ;
	menuIterator = 0;
	char menuString[17];
	sprintf(menuString, " %f Hz", frequency);
	LCDPrintln(menuString, TOP);
	LCDPrintStr(freqMenuOptions[menuIterator], BOTTOM, 0);
}

void LCDDutyMenu(void)
{
	menuState = DUTY;
	menuIterator = 0;
	char menuString[17];
	sprintf(menuString, " %f %%", duty);
	LCDPrintln(menuString, TOP);
	LCDPrintStr(pulseAndDutyMenuOptions[menuIterator], BOTTOM, 0);
}

void LCDPulseMenu(void)
{
	menuState = PULS;
	menuIterator = 0;
	char menuString[17];
	sprintf(menuString, " %f s", pulseTime);
	LCDPrintln(menuString, TOP);
	LCDPrintStr(pulseAndDutyMenuOptions[menuIterator], BOTTOM, 0);
}

void LCDUpdateMenu(void)
{
	if(FlagUpdateMenu == 1)
	{
		switch(menuState)
		{
			case MAIN: LCDPrintStr(mainMenuOptions[menuIterator%2],BOTTOM, 0); break;
			case FREQ: LCDPrintStr(freqMenuOptions[menuIterator%2],BOTTOM, 0); break;
			case DUTY:
			case PULS: LCDPrintStr(pulseAndDutyMenuOptions[menuIterator%2], BOTTOM, 0); break;
		}
		//return cursor to the user position
		LCDCommand(128+userCursorPosition);
		FlagUpdateMenu = 0;
	}
}

void showCursor(void)
{
	LCDCommand(0xE);
}

void hideCursor(void)
{
	LCDCommand(0xC);
}

void initLCD(void)
{
	strcpy(freqString, "256.0 Hz"); //initializes frequency string
	//2 display lines, 5x8 font, data 8-bits
	LCDCommand(0x38);
	//Display off, cursor off
	LCDCommand(0x8);
	//clear screen
	LCDClear();
	//Set entry mode to make cursor move right on character written
	LCDCommand(0x6);
	//Display on, cursor off
	LCDCommand(0xC);
}
//------------------------
// END LCD CODE
//========================


//========================
// BEGIN KEYPAD CODE
//------------------------
char scanKey(void)
{
	//does not return until a key is pressed

	/* PE0  1 2 3 A
	   PE1  4 5 6 B
input  PE2  7 8 9 C
pins   PE3  * 0 # D

			P P P P
	        C C C C   output
			0 1 2 3   pins
	*/
	uint8_t read;
	uint8_t row;
	uint8_t col;
	_delay_ms(450); //avoids accidentally pressing a button several thousand times
	while(1)
	{
		LCDUpdateMenu();
		for(col = 0; col<4; col++)
		{
			PORTC = (0xF & (~(1<<col))); //set a column low, keep the rest high
			for(row = 0; row<4; row++)
			{
				_delay_ms(0.5); //wait so that there's enough time for the electrons to walk over to the pin
				read = (PINE & (1<<row));
				//read pins from Port E, ignore all except current row's pin.
				//If the result is zero, a button press is detected
				if(read == 0)
				{
					//if a pin is pulled low
					return keys[4*row + col];
				}
			}
		}
	}
}

void enterFreqMenu(void)
{
	userCursorPosition = 1; //2nd character of the first line
	char userChoice;
	char numberBuffer[11];
	numberBuffer[10] = '\0'; //terminal
	float tempFreq;
	LCDFreqMenu(); //display menu and options
	LCDCommand(128 + userCursorPosition); //return cursor to user position
	showCursor();
	while(1)
	{
		userChoice = scanKey();
		//user pressed a number or a '.'
		if((userChoice >= '0' && userChoice <= '9') || userChoice == '.')
		{
			TCNT0 = 0; //reset timer counter
			LCDPrintChar(userChoice, TOP, userCursorPosition); //write character to screen
			numberBuffer[userCursorPosition-1] = userChoice; //and to the buffer
			userCursorPosition++; //and increment cursor position
			if(userCursorPosition == 11) //wrap back around
			{
				userCursorPosition = 1;
				LCDCommand(128+userCursorPosition); //return cursor to start of number
			}
		}
		else //user pressed a control key
		{
			switch(userChoice)
			{
				case 'A':
				case 'B':
				case 'C':
					break;
				case 'D':
					//Apply Changes
					//parse numberBuffer
					tempFreq = atof(numberBuffer);
					if(tempFreq >= F_CPU/8 || tempFreq < 61.0) // frequency cannot be more than 1/8 the CPU frequency, or less than 61 hz
						break;
					frequency = (tempFreq == 0.0) ? frequency : tempFreq; //store if successful conversion
					generateNewWaveform();
					userCursorPosition = 1;
					LCDFreqMenu(); //display menu and options
					LCDCommand(128 + userCursorPosition); //return cursor to user position
					break;
				case '#':
					//Back, discarding changes
					hideCursor();
					return;
			}
		}
	}
}

void enterDutyMenu(void)
{
	userCursorPosition = 1; //2nd character of the first line
	char userChoice;
	char numberBuffer[11];
	numberBuffer[10] = '\0'; //terminal
	float tempDuty;
	LCDDutyMenu(); //display menu and options
	LCDCommand(128 + userCursorPosition); //return cursor to user position
	showCursor();
	while(1)
	{
		userChoice = scanKey();
		//user pressed a number or a '.'
		if((userChoice >= '0' && userChoice <= '9') || userChoice == '.')
		{
			TCNT0 = 0; //reset timer counter
			LCDPrintChar(userChoice, TOP, userCursorPosition); //write character to screen
			numberBuffer[userCursorPosition-1] = userChoice; //and to the buffer
			userCursorPosition++; //and increment cursor position
			if(userCursorPosition == 11) //wrap back around
			{
				userCursorPosition = 1;
				LCDCommand(128+userCursorPosition); //return cursor to start of number
			}
		}
		else //user pressed a control key
		{
			switch(userChoice)
			{
				case 'A': //reset to 50%
				duty = 50.0;
				generateNewWaveform();
				userCursorPosition = 1;
				LCDDutyMenu();
				LCDCommand(128 + userCursorPosition);
				break;
				case 'B':
				case 'C':
				break;
				case 'D':
				//Apply Changes
				//parse numberBuffer
				tempDuty = atof(numberBuffer);
				if(tempDuty > 99.0 || tempDuty < 1.0) // duty must be between 1% and 99%
					break;
				duty = (tempDuty == 0.0) ? duty : tempDuty; //store if successful conversion
				generateNewWaveform();
				userCursorPosition = 1;
				LCDDutyMenu(); //display menu and options
				LCDCommand(128 + userCursorPosition); //return cursor to user position
				break;
				case '#':
				//Back, discarding changes
				hideCursor();
				return;
			}
		}
	}
}

void enterPulseMenu(void)
{
	userCursorPosition = 1; //2nd character of the first line
	char userChoice;
	char numberBuffer[11];
	numberBuffer[10] = '\0'; //terminal
	float tempPulseTime;
	LCDPulseMenu(); //display menu and options
	LCDCommand(128 + userCursorPosition); //return cursor to user position
	showCursor();
	while(1)
	{
		userChoice = scanKey();
		//user pressed a number or a '.'
		if((userChoice >= '0' && userChoice <= '9') || userChoice == '.')
		{
			TCNT0 = 0; //reset timer counter
			LCDPrintChar(userChoice, TOP, userCursorPosition); //write character to screen
			numberBuffer[userCursorPosition-1] = userChoice; //and to the buffer
			userCursorPosition++; //and increment cursor position
			if(userCursorPosition == 11) //wrap back around
			{
				userCursorPosition = 1;
				LCDCommand(128+userCursorPosition); //return cursor to start of number
			}
		}
		else //user pressed a control key
		{
			switch(userChoice)
			{
				case 'A': //reset to 0s
				pulseTime = 0.0;
				generateNewWaveform();
				userCursorPosition = 1;
				LCDPulseMenu();
				LCDCommand(128 + userCursorPosition);
				break;
				case 'B':
				case 'C':
				break;
				case 'D':
				//Apply Changes
				//parse numberBuffer
				tempPulseTime = atof(numberBuffer);
				if(tempPulseTime > 100.0) //must be less than 100 seconds
				{
					break;
				}
				pulseTime = (tempPulseTime == 0.0) ? pulseTime : tempPulseTime; //store if successful conversion
				generateNewWaveform();
				userCursorPosition = 1;
				LCDPulseMenu(); //display menu and options
				LCDCommand(128 + userCursorPosition); //return cursor to user position
				break;
				case '#':
				//Back, discarding changes
				hideCursor();
				return;
			}
		}
	}
}
//------------------------
// END KEYPAD CODE
//========================


//========================
// BEGIN GENERAL INIT CODE
//------------------------
void initGPIO(void)
{
	//Port B Outputs- PORTB0: LCD_R/W, PORTB1: LCD_RS, PORTB2: LCD_E, PORTB5: Waveform output
	DDRB = (1<<PORTB0) | (1<<PORTB1) | (1<<PORTB2) | (1<<PORTB5);
	PORTB = 0;

	//Port C Outputs- PORTC0: KEYPAD_Column0, PORTC1: KEYPAD_Column1, PORTC2: KEYPAD_Column2, PORTC3: KEYPAD_Column3
	DDRC = (1<<PORTC0) | (1<<PORTC1) | (1<<PORTC2) | (1<<PORTC3);
	PORTC = 0xF; //set PORTC[3:0] high

	//Port D Outputs- All, LCD_DataBus pins 0 to 7
	DDRD = 0xFF;
	PORTD = 0;

	//Port E Inputs- PE0: KEYPAD_Row0, PE1: KEYPAD_Row1, PE2: KEYPAD_Row2, PE3: KEYPAD_Row3
	DDRE = 0; //all inputs
	PORTE = 0xF; //Enable pull up resistors for PE[3:0]
}

void initTimers(void)
{
	//Timer0- used for alternating the display of menu options (lowest priority)
	TCCR0A = 0x0;
	TCCR0B = 0x5; //1024 prescaler
	TCNT0 = 0; //set counter to 0
	TIMSK0 = 1<<TOIE0; //Overflow interrupt To enable, set =1

	//Timer1- used for pulsing the waveform
	TCCR1A = 0;
	TCCR1B = 0x5; //1024 prescaler
	TCNT1 = 61630;
	TIMSK1 = 1;

	//Timer2- used for waveform generation (has highest priority)
	generateNewWaveform();
	TIFR0 = 1;
	TIFR2 = 1;
}
//------------------------
// END GENERAL INIT CODE
//========================


int main(void)
{
	initGPIO();
	initLCD();
	initTimers();
	sei();
	char userChoice = 0;
	while(1)
	{
		//get user input
		LCDMainMenu();
		userChoice = scanKey();
		switch(userChoice)
		{
			case 'A':
				enterFreqMenu();
				break;
			case 'B':
				enterDutyMenu();
				break;
			case 'C':
				enterPulseMenu();
				break;
			case 'D':
				toggleWaveformOutput();
				break;
			default:
				break;
		}
	}
}

//========================
// BEGIN ISRs
//------------------------
ISR(TIMER0_OVF_vect)
{
	sei();
	//menu options timer
	//overflows every 16.384ms
	TC0OverflowCount++;
	if(TC0OverflowCount == 100)
	{
		//every 1.6 seconds, flip menu
		TC0OverflowCount = 0;
		menuIterator++;
		FlagUpdateMenu = 1;
	}
}

ISR(TIMER1_OVF_vect)
{
	TCNT1 = 61630; //will overflow every ~250ms
	quarterSecondsPassed++;
	if(pulseTime != 0.0 && (quarterSecondsPassed >= pulseTime*4))
	{
		quarterSecondsPassed = 0;
		toggleWaveformOutput();
	}
}

ISR(TIMER2_OVF_vect)
{
	//waveform generator timer
	TCNT2 = outputHigh ? offTicks: onTicks;
	if(outputEnabled)
	{
		PORTB ^= (1<<PORTB5);
		outputHigh = !outputHigh;
	}
}
//------------------------
// END ISRs
//========================
