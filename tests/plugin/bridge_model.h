/* What bridge.c forwards to; the test executable defines it in bridge.cpp. */

#ifndef BRIDGE_MODEL_H
#define BRIDGE_MODEL_H

#include "carla_bridge.h"

#ifdef __cplusplus
extern "C" {
#endif

uint32_t model_abi_version(void);
CarlaBridgeSource *model_open(const char *socket, const char *stream, const uint8_t *device_uuid,
			      const uint8_t *driver_uuid, uint32_t width, uint32_t height, uint32_t channels,
			      uint32_t slots);
int model_import(CarlaBridgeSource *source, uint32_t slot, int memory_fd, int timeline_fd, uint64_t allocation_size,
		 uint32_t memory_type);
bool model_wanted(const CarlaBridgeSource *source);
int model_acquire(CarlaBridgeSource *source, CarlaBridgeAcquired *acquired);
int model_submit(CarlaBridgeSource *source, uint32_t slot, uint64_t frame, uint64_t timestamp_us);
int model_fail(CarlaBridgeSource *source, const char *message);
int model_cancel(CarlaBridgeSource *source, uint32_t slot);
void model_close(CarlaBridgeSource *source);
const char *model_error(void);

#ifdef __cplusplus
}
#endif

#endif
