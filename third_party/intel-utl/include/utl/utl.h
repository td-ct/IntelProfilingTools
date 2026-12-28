//==============================================================
// Copyright (C) Intel Corporation
//
// SPDX-License-Identifier: MIT
// =============================================================

#ifndef UTL_H_
#define UTL_H_

#include <stdint.h>

#include <utl/utl-defines.h>
#include <utl/utl-data-records.h>
#include <utl/utl_export.h>

/* clang-format off */
#if defined(__cplusplus)
extern "C" {
#endif

/**
 * @brief Retrieves the library version as numeric major/minor/patch components.
 *
 * The version is compiled into the library binary, so it reflects the library
 * actually loaded at runtime rather than the headers the caller built against.
 * Requires no session and may be called at any time.
 *
 * @param[out] major Receives the major version component.
 * @param[out] minor Receives the minor version component.
 * @param[out] patch Receives the patch version component.
 *
 * @return UT_SUCCESS on success.
 * @return UT_ERROR_INVALID_PARAMETER if major, minor, or patch is NULL.
 */
ut_result_t UTL_EXPORT utlGetVersion(uint32_t* major, uint32_t* minor, uint32_t* patch);

/**
 * @brief Retrieves the library version as a human-readable string.
 *
 * The string is "major.minor.patch", optionally followed by build metadata such
 * as a source revision (for example "0.8.0-a1b2c3d"). Like utlGetVersion, the
 * value is compiled into the library binary and requires no session. The
 * returned pointer is owned by the library, remains valid for the lifetime of
 * the process, and must not be freed by the caller.
 *
 * @param[out] version Receives a pointer to a library-owned version string.
 *
 * @return UT_SUCCESS on success.
 * @return UT_ERROR_INVALID_PARAMETER if version is NULL.
 */
ut_result_t UTL_EXPORT utlGetVersionString(const char** version);

/** Opaque session handle. Created by utlInitialize; destroyed by utlDestroy. */
typedef struct utlSession utlSession;

/**
 * @brief Creates a collection session and returns an opaque handle.
 *
 * Loads every collector plugin, and initializes them.
 *
 * TODO: Multi-session support. Today only one session is active at a time;
 * a second utlInitialize call while a session is alive returns the existing
 * handle rather than creating a new one. The plan is to lift per-session
 * state and allow multiple sessions

 * @param[out] session Receives the session handle on success; set to NULL on error.
 *
 * @return UT_SUCCESS on success.
 * @return UT_ERROR_INVALID_PARAMETER if session is NULL.
 */
ut_result_t UTL_EXPORT utlInitialize(utlSession** session);

/**
 * @brief Retrieves the aggregated, deduplicated list of capabilities as JSON.
 *
 * The returned document follows the unified config schema: a "schemaVersion"
 * string, a "parameters" array describing the output formats the session can
 * produce (an "output_formats" string-array parameter), and a "capabilities"
 * array whose entries are `{name, description?, units?}`. The "capabilities"
 * array may be empty when none are available; this differs from a config passed
 * to utlConfigure, which requires at least one capability. The returned pointer
 * is owned by the session and remains valid until utlDestroy. Callers must not
 * free it.
 *
 * @param[in]  session            Active session handle.
 * @param[out] capabilities_json  Receives a pointer to a session-owned JSON string.
 *
 * @return UT_SUCCESS on success.
 * @return UT_ERROR_INVALID_PARAMETER if session or capabilities_json is NULL.
 */
ut_result_t UTL_EXPORT utlGetCapabilities(utlSession* session, const char** capabilities_json);

/**
 * @brief Configures the session from a unified JSON config.
 *
 * The config is a "schemaVersion" string, a "parameters" array of typed
 * name/value entries (sampling interval, continuous mode, output path/formats,
 * and any additional tuning), and a "capabilities" array specifying what to
 * collect.
 *
 * @param[in] session      Active session handle.
 * @param[in] config_json  Unified config JSON.
 *
 * @return UT_SUCCESS on success.
 * @return UT_ERROR_INVALID_PARAMETER if session or config_json is NULL, or if
 *         a capability entry is malformed.
 * @return UT_ERROR_INVALID_CONFIGURATION if the config cannot be parsed.
 */
ut_result_t UTL_EXPORT utlConfigure(utlSession* session, const char* config_json);

/**
 * @brief Registers a data callback.
 *
 * The callback is invoked with a utlDataBundle whenever new data becomes
 * available during continuous-mode collection. The callback should return
 * quickly to avoid blocking the collection pipeline.
 *
 * Should be called between utlInitialize and utlStart; the callback applies to every
 * plugin that produces data in continuous mode.
 *
 * The user_context pointer is stored as-is and passed back to the callback on
 * every invocation, letting the callback reach caller-owned state without
 * relying on globals. The Unified Telemetry Library never dereferences it.
 *
 * @param[in] session        Active session handle.
 * @param[in] data_callback  Callback invoked for each data bundle.
 * @param[in] user_context   Opaque pointer passed back to the callback. May be
 *                           NULL.
 *
 * @return UT_SUCCESS on success.
 * @return UT_ERROR_INVALID_PARAMETER if session or data_callback is NULL.
 */
ut_result_t UTL_EXPORT utlSetDataCallback(utlSession* session,
                                          utlDataCallback data_callback,
                                          void* user_context);

/**
 * @brief Starts collection on every configured collector.
 *
 * Collection continues until utlStop is called or the session is destroyed.
 *
 * @param[in] session Active session handle.
 *
 * @return UT_SUCCESS on success.
 * @return UT_ERROR_INVALID_PARAMETER if session is NULL.
 */
ut_result_t UTL_EXPORT utlStart(utlSession* session);

/**
 * @brief Starts collection in a paused state on every configured collector.
 *
 * Collection infrastructure is set up but no data is gathered until
 * utlResume is called. Useful for aligning collection with an external
 * trigger.
 *
 * @param[in] session Active session handle.
 *
 * @return UT_SUCCESS on success.
 * @return UT_ERROR_INVALID_PARAMETER if session is NULL.
 */
ut_result_t UTL_EXPORT utlStartPaused(utlSession* session);

/**
 * @brief Stops collection on every configured collector.
 *
 * After stopping, call utlAggregateData to finalize output.
 *
 * @param[in] session Active session handle.
 *
 * @return UT_SUCCESS on success.
 * @return UT_ERROR_INVALID_PARAMETER if session is NULL.
 */
ut_result_t UTL_EXPORT utlStop(utlSession* session);

/**
 * @brief Temporarily pauses collection on every configured collector.
 *
 * Configuration is preserved; resume with utlResume.
 *
 * @param[in] session Active session handle.
 *
 * @return UT_SUCCESS on success.
 * @return UT_ERROR_INVALID_PARAMETER if session is NULL.
 */
ut_result_t UTL_EXPORT utlPause(utlSession* session);

/**
 * @brief Resumes previously paused collection on every configured collector.
 *
 * @param[in] session Active session handle.
 *
 * @return UT_SUCCESS on success.
 * @return UT_ERROR_INVALID_PARAMETER if session is NULL.
 */
ut_result_t UTL_EXPORT utlResume(utlSession* session);

/**
 * @brief Aggregates collected data into the configured output formats.
 *
 * Called after utlStop to finalize per-collector output files / streams.
 *
 * @param[in] session Active session handle.
 *
 * @return UT_SUCCESS on success.
 * @return UT_ERROR_INVALID_PARAMETER if session is NULL.
 */
ut_result_t UTL_EXPORT utlAggregateData(utlSession* session);

/**
 * @brief Tears down all collectors and invalidates the session.
 *
 * After this call, the session handle must not be used. A fresh session can
 * be created by calling utlInitialize again.
 *
 * @param[in] session Active session handle.
 *
 * @return UT_SUCCESS on success.
 * @return UT_ERROR_INVALID_PARAMETER if session is NULL.
 */
ut_result_t UTL_EXPORT utlDestroy(utlSession* session);

#if defined(__cplusplus)
}
#endif

#endif // UTL_H_
