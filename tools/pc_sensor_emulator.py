import serial, json, threading, argparse

parser = argparse.ArgumentParser()
parser.add_argument("--port", required=True, help="e.g. /dev/ttyACM0 or /dev/ttyUSB0")
parser.add_argument("--baud", type=int, default=115200)
args = parser.parse_args()

ser = serial.Serial(args.port, args.baud, timeout=0.5)

def read_logs():
    while True:
        line = ser.readline().decode(errors="ignore").strip()
        if line:
            print(f"\r[ESP32] {line}\n> ", end="", flush=True)

threading.Thread(target=read_logs, daemon=True).start()
print("Connected. Type '<temp> <hum>' (e.g. '36.5 40') or 'q' to quit:")

while True:
    val = input("> ").strip()
    if val.lower() == "q":
        break
    try:
        t, h = map(float, val.split())
        ser.write((json.dumps({"temp": t, "hum": h}) + "\n").encode())
    except ValueError:
        print("Format error. Example: 36.5 40")
