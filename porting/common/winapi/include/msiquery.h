// Win32 compatibility layer: <msiquery.h>. The database, view, record and summary information functions the root
// uses. The backend implements them: rust over the msi crate with a
// small SQL interpreter, gnome over libmsi. Until Phase 2 / 3 they fail with ERROR_CALL_NOT_IMPLEMENTED.
#pragma once

#include "msi.h"

#define MSIDBOPEN_READONLY (reinterpret_cast<LPCWSTR>(0))
#define MSIDBOPEN_TRANSACT (reinterpret_cast<LPCWSTR>(1))
#define MSIDBOPEN_DIRECT (reinterpret_cast<LPCWSTR>(2))
#define MSIDBOPEN_CREATE (reinterpret_cast<LPCWSTR>(3))
#define MSIDBOPEN_CREATEDIRECT (reinterpret_cast<LPCWSTR>(4))

enum MSICONDITION {
    MSICONDITION_FALSE = 0,
    MSICONDITION_TRUE = 1,
    MSICONDITION_NONE = 2,
    MSICONDITION_ERROR = 3,
};

enum MSIMODIFY {
    MSIMODIFY_SEEK = -1,
    MSIMODIFY_REFRESH = 0,
    MSIMODIFY_INSERT = 1,
    MSIMODIFY_UPDATE = 2,
    MSIMODIFY_ASSIGN = 3,
    MSIMODIFY_REPLACE = 4,
    MSIMODIFY_MERGE = 5,
    MSIMODIFY_DELETE = 6,
    MSIMODIFY_INSERT_TEMPORARY = 7,
    MSIMODIFY_VALIDATE = 8,
    MSIMODIFY_VALIDATE_NEW = 9,
    MSIMODIFY_VALIDATE_FIELD = 10,
    MSIMODIFY_VALIDATE_DELETE = 11,
};

enum MSICOLINFO {
    MSICOLINFO_NAMES = 0,
    MSICOLINFO_TYPES = 1,
};

#define MSI_NULL_INTEGER (static_cast<int>(0x80000000))

extern "C" {
// Databases
UINT WINAPI MsiOpenDatabaseW(LPCWSTR databasePath, LPCWSTR persist, MSIHANDLE* database);
UINT WINAPI MsiDatabaseCommit(MSIHANDLE database);
UINT WINAPI MsiDatabaseImportW(MSIHANDLE database, LPCWSTR folderPath, LPCWSTR fileName);
UINT WINAPI MsiDatabaseGetPrimaryKeysW(MSIHANDLE database, LPCWSTR tableName, MSIHANDLE* record);
MSICONDITION WINAPI MsiDatabaseIsTablePersistentW(MSIHANDLE database, LPCWSTR tableName);
MSIHANDLE WINAPI MsiGetLastErrorRecord(void);

// Views
UINT WINAPI MsiDatabaseOpenViewW(MSIHANDLE database, LPCWSTR query, MSIHANDLE* view);
UINT WINAPI MsiViewExecute(MSIHANDLE view, MSIHANDLE record);
UINT WINAPI MsiViewFetch(MSIHANDLE view, MSIHANDLE* record);
UINT WINAPI MsiViewModify(MSIHANDLE view, MSIMODIFY mode, MSIHANDLE record);
UINT WINAPI MsiViewGetColumnInfo(MSIHANDLE view, MSICOLINFO info, MSIHANDLE* record);

// Records
MSIHANDLE WINAPI MsiCreateRecord(UINT params);
UINT WINAPI MsiRecordGetFieldCount(MSIHANDLE record);
BOOL WINAPI MsiRecordIsNull(MSIHANDLE record, UINT field);
int WINAPI MsiRecordGetInteger(MSIHANDLE record, UINT field);
UINT WINAPI MsiRecordGetStringW(MSIHANDLE record, UINT field, LPWSTR value, LPDWORD valueLength);
UINT WINAPI MsiRecordSetInteger(MSIHANDLE record, UINT field, int value);
UINT WINAPI MsiRecordSetStringW(MSIHANDLE record, UINT field, LPCWSTR value);
UINT WINAPI MsiRecordSetStreamW(MSIHANDLE record, UINT field, LPCWSTR filePath);
UINT WINAPI MsiRecordReadStream(MSIHANDLE record, UINT field, char* data, LPDWORD dataLength);
UINT WINAPI MsiFormatRecordW(MSIHANDLE install, MSIHANDLE record, LPWSTR result, LPDWORD resultLength);

// Summary information
UINT WINAPI MsiGetSummaryInformationW(MSIHANDLE database, LPCWSTR databasePath, UINT updateCount, MSIHANDLE* summaryInfo);
UINT WINAPI MsiSummaryInfoGetPropertyW(MSIHANDLE summaryInfo, UINT property, UINT* dataType, INT* intValue,
                                       FILETIME* fileTimeValue, LPWSTR stringValue, LPDWORD stringValueLength);
UINT WINAPI MsiSummaryInfoSetPropertyW(MSIHANDLE summaryInfo, UINT property, UINT dataType, INT intValue,
                                       FILETIME* fileTimeValue, LPCWSTR stringValue);
UINT WINAPI MsiSummaryInfoPersist(MSIHANDLE summaryInfo);
}
