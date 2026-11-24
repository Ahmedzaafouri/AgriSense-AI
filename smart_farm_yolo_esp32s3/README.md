# Smart Farm Classifier: YOLO on ESP32-S3 (N16R8)

Classes: **fire, flood, normal, rain** (top-view farmland camera)

## Folder contents
| Item | What it is |
|---|---|
| `dataset/` | 200 images: train (40/class) + val (10/class) |
| `make_dataset.py` | script that generated the dataset |
| `train_and_convert.py` | trains YOLOv8n-cls, then exports ONNX and int8 `.espdl` |
| `farm_cls.onnx` | trained YOLO model (float) |
| `farm_cls.espdl` | **the model for the ESP32-S3** (int8, 1.5 MB) |
| `esp32_farm_cls/` | ESP-IDF project that runs the model |
| `firmware/` | ready-to-flash binaries |

## A) Flash the ready firmware (fastest)
```
pip install esptool
cd firmware
python -m esptool --chip esp32s3 -b 460800 write_flash --flash_mode dio --flash_size 16MB 0x0 bootloader.bin 0x8000 partition-table.bin 0x10000 esp32_farm_cls.bin
```
Open the serial monitor at 115200 baud. Every 3 s you will see:
```
I farm: image: fire     -> prediction: fire    (99%)
W farm: !!! ALERT: fire detected !!!
```
GPIO 2 turns ON (LED/buzzer) for fire or flood.

## B) Build it yourself (ESP-IDF v5.3+)
```
cd esp32_farm_cls
idf.py set-target esp32s3
idf.py build flash monitor
```

## C) Retrain (new images)
Put images in `dataset/train/<class>/` and `dataset/val/<class>/`, then run:
```
pip install ultralytics esp-ppq onnx onnxruntime onnxslim   # Python 3.10-3.12
python train_and_convert.py
```
Copy the new `farm_cls.espdl` to `esp32_farm_cls/main/model/`, then rebuild.

To test other images, replace the JPGs in `esp32_farm_cls/main/test_images/` (keep the names).

## How it works
1. **Train:** YOLOv8n-cls (Ultralytics), 96×96 input, 30 epochs.
2. **Export:** PyTorch → ONNX.
3. **Quantize:** ESP-PPQ converts ONNX to int8 `.espdl` for the ESP32-S3.
4. **Run:** ESP-DL loads the model from flash, then decodes the JPG, resizes it to 96×96, runs YOLO and prints the class.

Results: 100% validation accuracy (float) and 199/200 images correct after int8 quantization.
