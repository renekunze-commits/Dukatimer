import os

from skidl import *

# --- Set KiCad library path manually ---
# Path to the KiCad symbol library, read from the KICAD_SYMBOL_DIR environment variable
kicad_sym_dir = os.environ.get("KICAD_SYMBOL_DIR", "")
lib_search_paths[KICAD].append(kicad_sym_dir)
# -------------------------------------------

# Configuration for THT (perfboard-friendly footprints)
R_FOOTPRINT = 'Resistor_THT:R_Axial_DIN0207_L6.3mm_D2.5mm_P10.16mm_Horizontal'
C_FOOTPRINT = 'Capacitor_THT:C_Disc_D5.0mm_W2.5mm_P5.00mm'
CONN_1x01 = 'Connector_PinHeader_2.54mm:PinHeader_1x01_P2.54mm_Vertical'
CONN_1x02 = 'Connector_PinHeader_2.54mm:PinHeader_1x02_P2.54mm_Vertical'
CONN_1x03 = 'Connector_PinHeader_2.54mm:PinHeader_1x03_P2.54mm_Vertical'
CONN_1x04 = 'Connector_PinHeader_2.54mm:PinHeader_1x04_P2.54mm_Vertical'
CONN_1x10 = 'Connector_PinHeader_2.54mm:PinHeader_1x10_P2.54mm_Vertical'

# Global nets
gnd = Net('GND')
v33 = Net('+3V3')
v50 = Net('+5V')

# --- ESP32-S3 DevKitC-1 (2x22 pin header as physical representation) ---
esp_left = Part('Connector_Generic', 'Conn_01x22', footprint='Connector_PinHeader_2.54mm:PinHeader_1x22_P2.54mm_Vertical')
esp_right = Part('Connector_Generic', 'Conn_01x22', footprint='Connector_PinHeader_2.54mm:PinHeader_1x22_P2.54mm_Vertical')

# ESP power supply
esp_left['1'] += v33
esp_left['2'] += v33
esp_left['21'] += v50
esp_left['22'] += gnd

esp_right['1'] += gnd
esp_right['21'] += gnd
esp_right['22'] += gnd

# --- Level shifter 74AHCT125N (DIP-14) for WS2812B ---
shifter = Part('74xx', '74LS125', footprint='Package_DIP:DIP-14_W7.62mm')
shifter['VCC'] += v50
shifter['GND'] += gnd
# Use channel 1: /OE (pin 1) tied to GND = permanently enabled, A (pin 2) = ESP IN, Y (pin 3) = 5V OUT
shifter['1'] += gnd 
esp_right['17'] += shifter['2'] # J3-17 (GPIO 47) -> Shifter IN

matrix_conn = Part('Connector_Generic', 'Conn_01x03', footprint=CONN_1x03)
matrix_conn['1'] += v50
matrix_conn['2'] += shifter['3'] # Shifter OUT -> Matrix DIN
matrix_conn['3'] += gnd

# --- Helper function: hardware RC filter (debouncing) ---
def add_rc_filter(gpio_pin, pullup_val, cap_val, name_prefix):
    r = Part('Device', 'R', value=pullup_val, footprint=R_FOOTPRINT)
    c = Part('Device', 'C', value=cap_val, footprint=C_FOOTPRINT)
    conn = Part('Connector_Generic', 'Conn_01x01', footprint=CONN_1x01)
    
    r['1'] += v33
    r['2'] += gpio_pin
    c['1'] += gpio_pin
    c['2'] += gnd
    conn['1'] += gpio_pin # Connection for the external cable (encoder phase or button)

# 4x encoder RC filters (10k, 10nF)
add_rc_filter(esp_left['4'], '10k', '10nF', 'ENC1_A') # J1-04 (GPIO 4)
add_rc_filter(esp_left['5'], '10k', '10nF', 'ENC1_B') # J1-05 (GPIO 5)
add_rc_filter(esp_left['6'], '10k', '10nF', 'ENC2_A') # J1-06 (GPIO 6)
add_rc_filter(esp_left['7'], '10k', '10nF', 'ENC2_B') # J1-07 (GPIO 7)

# 2x external button RC filters (4.7k, 100nF)
add_rc_filter(esp_left['12'], '4.7k', '100nF', 'BTN_PROBE') # J1-12 (GPIO 8)
add_rc_filter(esp_left['19'], '4.7k', '100nF', 'BTN_FOOT')  # J1-19 (GPIO 13)

# --- 10x front buttons (direct, since the ESP's INPUT_PULLUP is used) ---
front_btn_conn = Part('Connector_Generic', 'Conn_01x10', footprint=CONN_1x10)
front_btn_conn['1'] += esp_right['2']  # J3-02 (GPIO 43) UP
front_btn_conn['2'] += esp_right['3']  # J3-03 (GPIO 44) DOWN
front_btn_conn['3'] += esp_right['4']  # J3-04 (GPIO 1)  LEFT
front_btn_conn['4'] += esp_right['5']  # J3-05 (GPIO 2)  RIGHT
front_btn_conn['5'] += esp_right['6']  # J3-06 (GPIO 42) OK
front_btn_conn['6'] += esp_right['7']  # J3-07 (GPIO 41) BACK
front_btn_conn['7'] += esp_right['8']  # J3-08 (GPIO 40) CLEAR
front_btn_conn['8'] += esp_right['9']  # J3-09 (GPIO 39) FSTOP
front_btn_conn['9'] += esp_right['10'] # J3-10 (GPIO 38) ZERO
front_btn_conn['10'] += esp_right['16']# J3-16 (GPIO 48) START

# --- 2x toggle switches (ON-OFF-ON) ---
sw1_conn = Part('Connector_Generic', 'Conn_01x03', footprint=CONN_1x03)
sw1_conn['1'] += esp_left['15'] # J1-15 (GPIO 9)  Focus
sw1_conn['2'] += gnd            # Center = common GND
sw1_conn['3'] += esp_left['16'] # J1-16 (GPIO 10) Safelight

sw2_conn = Part('Connector_Generic', 'Conn_01x03', footprint=CONN_1x03)
sw2_conn['1'] += esp_left['18'] # J1-18 (GPIO 12) Room light: cleaning light
sw2_conn['2'] += gnd            # Center = common GND
sw2_conn['3'] += esp_left['17'] # J1-17 (GPIO 11) Room light: red

# --- I2C buses (4.7k pull-ups) ---
def add_i2c_bus(sda_pin, scl_pin, conn_size):
    r_sda = Part('Device', 'R', value='4.7k', footprint=R_FOOTPRINT)
    r_scl = Part('Device', 'R', value='4.7k', footprint=R_FOOTPRINT)
    r_sda['1'] += v33
    r_sda['2'] += sda_pin
    r_scl['1'] += v33
    r_scl['2'] += scl_pin
    
    conn = Part('Connector_Generic', f'Conn_01x0{conn_size}', footprint=f'Connector_PinHeader_2.54mm:PinHeader_1x0{conn_size}_P2.54mm_Vertical')
    conn['1'] += v50 
    conn['2'] += gnd
    conn['3'] += sda_pin
    conn['4'] += scl_pin
    return conn

# Bus 0 (Front)
add_i2c_bus(esp_left['8'], esp_left['9'], 4)   # J1-08 (GPIO 15), J1-09 (GPIO 16)
# Bus 1 (head)
add_i2c_bus(esp_left['10'], esp_left['11'], 4) # J1-10 (GPIO 17), J1-11 (GPIO 18)

# --- Relay & buzzer ---
relay_conn = Part('Connector_Generic', 'Conn_01x03', footprint=CONN_1x03)
relay_conn['1'] += v50
relay_conn['2'] += gnd
relay_conn['3'] += esp_left['20']   # J1-20 (GPIO 14) relay trigger

buzzer_conn = Part('Connector_Generic', 'Conn_01x02', footprint=CONN_1x02)
buzzer_conn['1'] += esp_right['18'] # J3-18 (GPIO 21) Buzzer PWM
buzzer_conn['2'] += gnd

# Generate the netlist
generate_netlist(file_='dukatimer.net')
print("Netzliste 'dukatimer.net' erfolgreich erstellt.")