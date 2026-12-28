//==============================================================
// Copyright (C) Intel Corporation
//
// SPDX-License-Identifier: MIT
// =============================================================

#ifndef _UTL_DATA_RECORDS_H_
#define _UTL_DATA_RECORDS_H_

#include <stdint.h>
#include <utl/utl-defines.h>
#include <utl/utl_export.h>

#if defined(__cplusplus)
extern "C" {
#endif

/**
 * Opaque data bundle delivered to the data callback. Query the number of
 * records with utlDataBundleGetCount, then read each record with the
 * utlRecordGet* accessors. An accessor for a field the record type does
 * not carry returns UT_ERROR_RECORD_TYPE_NOT_PRESENT.
 */
typedef struct _utlDataBundle utlDataBundle;

/**
 * @brief Callback invoked with a data bundle during continuous collection.
 *
 * @param data_bundle  Records available for this delivery. Valid only for the
 *                     duration of the callback.
 * @param user_context Opaque pointer supplied at registration, passed back
 *                     unchanged on every invocation. May be NULL.
 */
typedef void (*utlDataCallback)(utlDataBundle* data_bundle, void* user_context);

/**
 * @brief Retrieves the number of records in a data bundle.
 *
 * @param bundle Data bundle delivered to the data callback.
 * @param count  Receives the record count; valid indices for the record
 *               accessors are [0, *count).
 * @return ut_result_t Result code indicating success or failure.
 */
ut_result_t UTL_EXPORT
utlDataBundleGetCount(utlDataBundle* bundle, uint32_t* count);

/***************************
 * Record Access Functions *
 ***************************/

/*
 * Each accessor reads one field from the record at record_index. It returns
 * UT_ERROR_INVALID_PARAMETER for a null bundle, a null out-parameter, an
 * out-of-range record_index, or a malformed bundle, and
 * UT_ERROR_RECORD_TYPE_NOT_PRESENT when the record type does not carry the
 * requested field. When the record type carries the field but no value is
 * available for it, the accessor returns UT_ERROR_RECORD_NOT_FOUND and still
 * writes a safe default (empty string or 0) to the out-parameter.
 *
 * Any const char* returned by a string accessor is valid only for the duration
 * of the data callback that received the bundle; copy it if you need to keep it.
 */

/**
 * @brief Retrieves the name of the record at the given index.
 *
 * The name is the metric/sample name.
 * The returned string is owned by the bundle; callers must not modify
 * or free it.
 *
 * @param bundle       Data bundle delivered to the data callback.
 * @param record_index Zero-based record index; must be < the count from
 *                     utlDataBundleGetCount.
 * @param name         Pointer to store the retrieved name string
 * @return ut_result_t Result code indicating success or failure
 */
ut_result_t UTL_EXPORT
utlRecordGetName(utlDataBundle* bundle, uint32_t record_index,
                 const char** name);

/**
 * @brief Retrieves the device associated with the record at the given index.
 *
 * @param bundle       Data bundle delivered to the data callback.
 * @param record_index Zero-based record index; must be < the count from
 *                     utlDataBundleGetCount.
 * @param device       Pointer to store the retrieved device string
 * @return ut_result_t Result code indicating success or failure
 */
ut_result_t UTL_EXPORT
utlRecordGetDevice(utlDataBundle* bundle, uint32_t record_index,
                   const char** device);

/**
 * @brief Retrieves the descriptor of the record at the given index.
 *
 * @param bundle       Data bundle delivered to the data callback.
 * @param record_index Zero-based record index; must be < the count from
 *                     utlDataBundleGetCount.
 * @param descriptor   Pointer to store the retrieved descriptor string
 * @return ut_result_t Result code indicating success or failure
 */
ut_result_t UTL_EXPORT
utlRecordGetDescriptor(utlDataBundle* bundle, uint32_t record_index,
                       const char** descriptor);

/**
 * @brief Retrieves the unit of measurement for the record at the given index.
 *
 * @param bundle       Data bundle delivered to the data callback.
 * @param record_index Zero-based record index; must be < the count from
 *                     utlDataBundleGetCount.
 * @param unit         Pointer to store the retrieved unit string
 * @return ut_result_t Result code indicating success or failure
 */
ut_result_t UTL_EXPORT
utlRecordGetUnit(utlDataBundle* bundle, uint32_t record_index,
                 const char** unit);

/**
 * @brief Retrieves the measured value of the record at the given index.
 *
 * @param bundle       Data bundle delivered to the data callback.
 * @param record_index Zero-based record index; must be < the count from
 *                     utlDataBundleGetCount.
 * @param value        Pointer to store the retrieved value
 * @return ut_result_t Result code indicating success or failure
 */
ut_result_t UTL_EXPORT
utlRecordGetValue(utlDataBundle* bundle, uint32_t record_index, double* value);

/**
 * @brief Retrieves the timestamp of the record at the given index.
 *
 * @param bundle       Data bundle delivered to the data callback.
 * @param record_index Zero-based record index; must be < the count from
 *                     utlDataBundleGetCount.
 * @param timestamp    Pointer to store the retrieved timestamp value
 * @return ut_result_t Result code indicating success or failure
 */
ut_result_t UTL_EXPORT
utlRecordGetTimestamp(utlDataBundle* bundle, uint32_t record_index,
                      uint64_t* timestamp);

/**
 * @brief Retrieves the duration of the record at the given index.
 *
 * @param bundle       Data bundle delivered to the data callback.
 * @param record_index Zero-based record index; must be < the count from
 *                     utlDataBundleGetCount.
 * @param duration     Pointer to store the retrieved duration value
 * @return ut_result_t Result code indicating success or failure
 */
ut_result_t UTL_EXPORT
utlRecordGetDuration(utlDataBundle* bundle, uint32_t record_index,
                     uint64_t* duration);

/**
 * @brief Retrieves the process ID of the record at the given index.
 *
 * @param bundle       Data bundle delivered to the data callback.
 * @param record_index Zero-based record index; must be < the count from
 *                     utlDataBundleGetCount.
 * @param pid          Pointer to store the retrieved process ID value
 * @return ut_result_t Result code indicating success or failure
 */
ut_result_t UTL_EXPORT
utlRecordGetPid(utlDataBundle* bundle, uint32_t record_index, uint32_t* pid);

/**
 * @brief Retrieves the process name of the record at the given index.
 *
 * @param bundle       Data bundle delivered to the data callback.
 * @param record_index Zero-based record index; must be < the count from
 *                     utlDataBundleGetCount.
 * @param process_name Pointer to store the retrieved process name string
 * @return ut_result_t Result code indicating success or failure
 */
ut_result_t UTL_EXPORT
utlRecordGetProcessName(utlDataBundle* bundle, uint32_t record_index,
                        const char** process_name);

/**
 * @brief Retrieves the instruction pointer of the record at the given index.
 *
 * @param bundle       Data bundle delivered to the data callback.
 * @param record_index Zero-based record index; must be < the count from
 *                     utlDataBundleGetCount.
 * @param ip           Pointer to store the retrieved instruction pointer
 * @return ut_result_t Result code indicating success or failure
 */
ut_result_t UTL_EXPORT
utlRecordGetIp(utlDataBundle* bundle, uint32_t record_index, uint64_t* ip);

/**
 * @brief Retrieves the timestamp counter (TSC) of the record at the given index.
 *
 * @param bundle       Data bundle delivered to the data callback.
 * @param record_index Zero-based record index; must be < the count from
 *                     utlDataBundleGetCount.
 * @param tsc          Pointer to store the retrieved TSC value
 * @return ut_result_t Result code indicating success or failure
 */
ut_result_t UTL_EXPORT
utlRecordGetTsc(utlDataBundle* bundle, uint32_t record_index, uint64_t* tsc);

/**
 * @brief Retrieves the thread ID of the record at the given index.
 *
 * @param bundle       Data bundle delivered to the data callback.
 * @param record_index Zero-based record index; must be < the count from
 *                     utlDataBundleGetCount.
 * @param tid          Pointer to store the retrieved os thread ID value
 * @return ut_result_t Result code indicating success or failure
 */
ut_result_t UTL_EXPORT
utlRecordGetTid(utlDataBundle* bundle, uint32_t record_index, uint32_t* tid);

/**
 * @brief Retrieves the CPU number of the record at the given index.
 *
 * @param bundle       Data bundle delivered to the data callback.
 * @param record_index Zero-based record index; must be < the count from
 *                     utlDataBundleGetCount.
 * @param cpu          Pointer to store the retrieved CPU number
 * @return ut_result_t Result code indicating success or failure
 */
ut_result_t UTL_EXPORT
utlRecordGetCpu(utlDataBundle* bundle, uint32_t record_index, uint32_t* cpu);

/**
 * @brief Retrieves the sample-after value of the record at the given index.
 *
 * @param bundle             Data bundle delivered to the data callback.
 * @param record_index       Zero-based record index; must be < the count from
 *                           utlDataBundleGetCount.
 * @param sample_after_value Pointer to store the retrieved sample-after value
 * @return ut_result_t Result code indicating success or failure
 */
ut_result_t UTL_EXPORT
utlRecordGetSampleAfterValue(utlDataBundle* bundle, uint32_t record_index,
                             uint64_t* sample_after_value);

#if defined(__cplusplus)
}
#endif

#endif  // _UTL_DATA_RECORDS_H_
