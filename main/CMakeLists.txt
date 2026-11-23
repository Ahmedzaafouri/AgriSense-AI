idf_component_register(
    SRCS "ai_yolo_cmd.cpp"
    INCLUDE_DIRS "."
)

spiffs_create_partition_image(storage ../spiffs_data FLASH_IN_PROJECT)