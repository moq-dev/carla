/*
 * The bridge library the plugin loads, forwarding each entry point to the
 * model in bridge.cpp. In C, so the header's C side is what defines them.
 */

#include "carla_bridge.h"
#include "bridge_model.h"

uint32_t carla_bridge_abi_version(void)
{
	return model_abi_version();
}

CarlaBridgeSource *carla_bridge_source_open(const char *socket, const char *stream, const uint8_t *device_uuid,
					    const uint8_t *driver_uuid, uint32_t width, uint32_t height, uint32_t channels,
					    uint32_t slots)
{
	return model_open(socket, stream, device_uuid, driver_uuid, width, height, channels, slots);
}

int carla_bridge_source_import(CarlaBridgeSource *source, uint32_t slot, int memory_fd, int timeline_fd,
			       uint64_t allocation_size, uint32_t memory_type)
{
	return model_import(source, slot, memory_fd, timeline_fd, allocation_size, memory_type);
}

bool carla_bridge_source_wanted(const CarlaBridgeSource *source)
{
	return model_wanted(source);
}

int carla_bridge_source_acquire(CarlaBridgeSource *source, CarlaBridgeAcquired *acquired)
{
	return model_acquire(source, acquired);
}

int carla_bridge_source_submit(CarlaBridgeSource *source, uint32_t slot, uint64_t frame, uint64_t timestamp_us)
{
	return model_submit(source, slot, frame, timestamp_us);
}

int carla_bridge_source_fail(CarlaBridgeSource *source, const char *message)
{
	return model_fail(source, message);
}

int carla_bridge_source_cancel(CarlaBridgeSource *source, uint32_t slot)
{
	return model_cancel(source, slot);
}

void carla_bridge_source_close(CarlaBridgeSource *source)
{
	model_close(source);
}

const char *carla_bridge_error(void)
{
	return model_error();
}
