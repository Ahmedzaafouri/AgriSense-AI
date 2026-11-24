# AgriSense-AI — Train a YOLO11n Model on Real Images

How to train a custom detector on your own photos and run it on the **ESP32-S3** with **ESP-DL** (INT8).

## 1. Collect images
- Take **100–300 real photos per class** with the camera you will deploy (same lighting, distance, background).
- Vary angle, light and background; include some images with **no object**.
- Keep images ≤ 80 KB JPEG (firmware limit).

## 2. Label
Use [Label Studio](https://labelstud.io), [CVAT](https://cvat.ai) or [Roboflow](https://roboflow.com) and export in **YOLO format**:

```text
dataset/
├── images/{train,val}/*.jpg
├── labels/{train,val}/*.txt   # one line per box: class cx cy w h (normalized 0–1)
└── data.yaml
```

```yaml
# data.yaml
path: dataset
train: images/train
val: images/val
names: {0: stop, 1: water}
```
Split about **80 % train / 20 % val**.

## 3. Train
```bash
pip install ultralytics
yolo detect train model=yolo11n.pt data=dataset/data.yaml imgsz=320 epochs=100 batch=16
```
The best weights are saved to `runs/detect/train/weights/best.pt`. Check `mAP50` in the results (aim for > 0.8).

## 4. Export to ONNX
```bash
yolo export model=runs/detect/train/weights/best.pt format=onnx imgsz=320 opset=13 simplify=True
```

## 5. Quantize to `.espdl` (INT8)
```bash
pip install esp-ppq
```
```python
from esp_ppq.api import espdl_quantize_onnx
# calib_loader: DataLoader of ~100 preprocessed val images, shape [1,3,320,320]
espdl_quantize_onnx(
    onnx_import_file="best.onnx",
    espdl_export_file="yolo11n_custom.espdl",
    calib_dataloader=calib_loader,
    calib_steps=32,
    input_shape=[1, 3, 320, 320],
    target="esp32s3",
    num_of_bits=8,
    device="cpu",
)
```
For the full scripts, follow the ESP-DL guide [How to deploy YOLO11n](https://github.com/espressif/esp-dl/blob/master/docs/en/tutorials/how_to_deploy_yolo11n.rst) and its [quantization example](https://github.com/espressif/esp-dl/tree/master/examples/tutorial/how_to_quantize_model/quantize_yolo11n).

## 6. Deploy
1. Put `yolo11n_custom.espdl` in the firmware (flash partition or embedded in `firmware/main/`).
2. Load it with `dl::Model` instead of the COCO model.
3. Map your class IDs to actions (e.g. `0 → EMERGENCY_STOP`, `1 → START_IRRIGATION`).
4. Build and flash: `idf.py build flash monitor`.

**Tip:** if real-world accuracy is low, add more photos of the failing cases and retrain.
