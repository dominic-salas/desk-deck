// Everything the board says to the PC after it has started.
#pragma once
#include <Arduino.h>
#include <freertos/stream_buffer.h>

// The USB chip can lose bytes when they reach it faster than the PC collects them.
// So lines wait here and leave 8 bytes a millisecond, which is less than the link
// carries, from the core that does not draw.
class Outbox {
public:
    void begin() {
        waiting_ = xStreamBufferCreate(2048, 1);
        xTaskCreatePinnedToCore(run, "outbox", 2048, this, 2, nullptr, 0);
    }
    void send(const char* line) {
        size_t length = strlen(line);
        // a whole line or none: half of one would spoil the next
        if (xStreamBufferSpacesAvailable(waiting_) < length + 1) return;
        xStreamBufferSend(waiting_, line, length, 0);
        xStreamBufferSend(waiting_, "\n", 1, 0);
    }

private:
    static void run(void* self) {
        StreamBufferHandle_t waiting = static_cast<Outbox*>(self)->waiting_;
        uint8_t bytes[8];
        for (;;) {
            Serial.write(bytes, xStreamBufferReceive(waiting, bytes, sizeof bytes, portMAX_DELAY));
            vTaskDelay(1);
        }
    }

    StreamBufferHandle_t waiting_ = nullptr;
};

inline Outbox outbox;
