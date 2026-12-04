/* kaiHEN code memory for the mod loader. See hen_kaihen.h. */
#include "hen_kaihen.h"

#include <kaihen.h>
#include <stdio.h>
#include <string.h>

#define HEN_MIN_PROTOCOL 14

static Service s_ro;
static Mutex s_lock;
static int s_state;  /* 0 not decided, 1 ready, -1 not available */
static char s_status[96] = "not checked";

static void decide(void)
{
	Service hen;
	HenStatus st;
	memset(&st, 0, sizeof st);
	Result rc = kaihenGetRoSession(&s_ro);
	if (R_SUCCEEDED(rc)) {
		rc = kaihenOpenHomebrewSession(&s_ro, &hen);
		if (R_SUCCEEDED(rc)) {
			rc = henGetStatus(&hen, &st);
			serviceClose(&hen);
		}
	}
	if (R_FAILED(rc)) {
		snprintf(s_status, sizeof s_status, "kaiHEN is not available (result 0x%x)", rc);
		s_state = -1;
	} else if (st.protocol_version < HEN_MIN_PROTOCOL) {
		snprintf(s_status, sizeof s_status, "kaiHEN protocol %u is older than %d", (unsigned)st.protocol_version,
			HEN_MIN_PROTOCOL);
		s_state = -1;
	} else {
		snprintf(s_status, sizeof s_status, "kaiHEN protocol %u", (unsigned)st.protocol_version);
		s_state = 1;
	}
}

int hen_kaihen_ready(void)
{
	mutexLock(&s_lock);
	if (s_state == 0) {
		decide();
	}
	const int ready = s_state > 0;
	mutexUnlock(&s_lock);
	return ready;
}

const char *hen_kaihen_status(void)
{
	return s_status;
}

Result hen_map_image_rx(void *destination, void *source, size_t size)
{
	if (!hen_kaihen_ready()) {
		return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
	}
	const KaihenJitImageRange range = {0, size, Perm_Rx, 0};
	return kaihenMapJitImage(destination, source, size, &range, 1);
}

Result hen_map_image(void *destination, void *source, size_t size, const hen_image_range *ranges, size_t count)
{
	KaihenJitImageRange r[32];
	if (count == 0 || count > 32) {
		return MAKERESULT(Module_Libnx, LibnxError_BadInput);
	}
	if (!hen_kaihen_ready()) {
		return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
	}
	for (size_t i = 0; i < count; i++) {
		r[i] = (KaihenJitImageRange){ranges[i].offset, ranges[i].size, ranges[i].perm, 0};
	}
	return kaihenMapJitImage(destination, source, size, r, count);
}

Result hen_unmap_image(void *destination, void *source, size_t size)
{
	if (!hen_kaihen_ready()) {
		return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
	}
	return kaihenUnmapJitImage(destination, source, size);
}

Result hen_write_code(void *address, const void *expected, const void *replacement, size_t size)
{
	if (address == NULL || replacement == NULL || size == 0 || size > 0x1000) {
		return MAKERESULT(Module_Libnx, LibnxError_BadInput);
	}
	if (!hen_kaihen_ready()) {
		return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
	}
	unsigned char payload[0x2000];
	size_t payload_size = 0;
	KaihenCodeWrite write = {(u64)(uintptr_t)address, (u32)size, 0};
	if (expected != NULL) {
		write.flags = KaihenCodeWriteFlag_CheckExpected;
		memcpy(payload, expected, size);
		payload_size = size;
	}
	memcpy(payload + payload_size, replacement, size);
	payload_size += size;
	u32 written = 0;
	mutexLock(&s_lock);
	const Result rc = kaihenWriteCode(&s_ro, &write, 1, payload, payload_size, &written);
	mutexUnlock(&s_lock);
	return rc;
}
