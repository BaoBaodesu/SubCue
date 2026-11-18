#include "inference/inference_process_group.h"

#include <QtCore/QList>
#include <QtCore/QThread>

namespace subcue {

bool InferenceProcessGroup::prepare(QProcess &process)
{
#ifdef Q_OS_WIN
    job_ = CreateJobObjectW(nullptr, nullptr);
    if (!job_) return false;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!SetInformationJobObject(job_, JobObjectExtendedLimitInformation, &limits, sizeof(limits))) return false;
    SIZE_T bytes = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes);
    attributes_.resize(static_cast<qsizetype>(bytes));
    startup_.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributes_.data());
    if (!InitializeProcThreadAttributeList(startup_.lpAttributeList, 1, 0, &bytes)) return false;
    initialized_ = true;
    if (!UpdateProcThreadAttribute(startup_.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_JOB_LIST, &job_, sizeof(job_), nullptr, nullptr)) return false;
    process.setCreateProcessArgumentsModifier([this](QProcess::CreateProcessArguments *args) {
        startup_.StartupInfo = *args->startupInfo;
        startup_.StartupInfo.cb = sizeof(startup_);
        args->startupInfo = &startup_.StartupInfo;
        args->flags |= EXTENDED_STARTUPINFO_PRESENT;
    });
#else
    Q_UNUSED(process);
#endif
    return true;
}

void InferenceProcessGroup::terminate()
{
#ifdef Q_OS_WIN
    if (!job_) return;
    QList<HANDLE> processes;
    QByteArray data(sizeof(JOBOBJECT_BASIC_PROCESS_ID_LIST) + 16 * sizeof(ULONG_PTR), '\0');
    while (true) {
        auto *ids = reinterpret_cast<JOBOBJECT_BASIC_PROCESS_ID_LIST *>(data.data());
        if (QueryInformationJobObject(job_, JobObjectBasicProcessIdList, ids, static_cast<DWORD>(data.size()), nullptr)) {
            for (DWORD i = 0; i < ids->NumberOfProcessIdsInList; ++i) {
                if (const HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, static_cast<DWORD>(ids->ProcessIdList[i]))) processes.append(process);
            }
            break;
        }
        if (GetLastError() != ERROR_MORE_DATA) break;
        data.resize(sizeof(JOBOBJECT_BASIC_PROCESS_ID_LIST) + static_cast<qsizetype>(ids->NumberOfAssignedProcesses) * sizeof(ULONG_PTR));
    }
    TerminateJobObject(job_, 1);
    for (const HANDLE process : processes) {
        WaitForSingleObject(process, INFINITE);
        CloseHandle(process);
    }
#endif
}

InferenceProcessGroup::~InferenceProcessGroup()
{
#ifdef Q_OS_WIN
    if (job_) {
        terminate();
        JOBOBJECT_BASIC_ACCOUNTING_INFORMATION accounting{};
        while (QueryInformationJobObject(job_, JobObjectBasicAccountingInformation, &accounting, sizeof(accounting), nullptr)
            && accounting.ActiveProcesses > 0) QThread::msleep(10);
        CloseHandle(job_);
    }
    if (initialized_) DeleteProcThreadAttributeList(startup_.lpAttributeList);
#endif
}

} // namespace subcue
