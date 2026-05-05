#include "MPConfig.h"
#include "../io/keyboard.h"
#include "../io/video.h" // tmp
#include "../util/memory.h"
#include "../util/string.h"

// MP 설정 테이블을 관리하는 자료구조
static MPCONFIGRUATIONMANAGER gs_stMPConfigurationManager = {
    0,
};

/**
 * BIOS의 영역에서 MP Floating Header를 찾아서 그 주소를 반환
 */
BOOL kFindMPFloatingPointerAddress(QWORD* pstAddress) {
    // 확장 BIOS 데이터 영역을 검색하여 MP 플로팅 포인터를 찾음
    // 확장 BIOS 데이터 영역은 0x040E에서 세그먼트의 시작 어드레스를 찾을 수 있음
    QWORD qwEBDAAddress = *(WORD*)(0x040E);
    // 세그먼트의 시작 어드레스이므로 16을 곱하여 실제 물리 어드레스로 변환
    qwEBDAAddress *= 16;

    for (char* pcMPFloatingPointer = (char*)qwEBDAAddress; (QWORD)pcMPFloatingPointer <= (qwEBDAAddress + 1024);
         pcMPFloatingPointer++) {
        if (kMemCmp(pcMPFloatingPointer, "_MP_", 4) == 0) {
            *pstAddress = (QWORD)pcMPFloatingPointer;
            return TRUE;
        }
    }

    // 시스템 기본 메모리의 끝부분에서 1Kbyte 미만인 영역을 검색하여 MP 플로팅 포인터를 찾음
    // 시스템 기본 메모리는 0x0413에서 Kbyte 단위로 정렬된 값을 찾을 수 있음
    QWORD qwSystemBaseMemory = *(WORD*)0x0413;
    // Kbyte 단위로 저장된 값이므로 1024를 곱해 실제 물리 어드레스로 변환
    qwSystemBaseMemory *= 1024;

    for (char* pcMPFloatingPointer = (char*)(qwSystemBaseMemory - 1024);
         (QWORD)pcMPFloatingPointer <= qwSystemBaseMemory;
         pcMPFloatingPointer++) {
        if (kMemCmp(pcMPFloatingPointer, "_MP_", 4) == 0) {
            *pstAddress = (QWORD)pcMPFloatingPointer;
            return TRUE;
        }
    }

    // BIOS의 ROM 영역을 검색하여 MP 플로팅 포인터를 찾음
    for (char* pcMPFloatingPointer = (char*)0x0F0000; (QWORD)pcMPFloatingPointer < 0x0FFFFF; pcMPFloatingPointer++) {
        if (kMemCmp(pcMPFloatingPointer, "_MP_", 4) == 0) {
            *pstAddress = (QWORD)pcMPFloatingPointer;
            return TRUE;
        }
    }

    return FALSE;
}

/**
 * MP 설정 테이블을 분석해서 필요한 정보를 저장하는 함수
 */
BOOL kAnalysisMPConfigurationTable(void) {
    // 자료구조 초기화
    kMemSet(&gs_stMPConfigurationManager, 0, sizeof(MPCONFIGRUATIONMANAGER));
    gs_stMPConfigurationManager.bISABusID = 0xFF;

    // MP 플로팅 포인터의 어드레스를 구함
    QWORD qwMPFloatingPointerAddress;
    if (kFindMPFloatingPointerAddress(&qwMPFloatingPointerAddress) == FALSE) {
        return FALSE;
    }

    // MP 플로팅 테이블 설정
    MPFLOATINGPOINTER* pstMPFloatingPointer = (MPFLOATINGPOINTER*)qwMPFloatingPointerAddress;
    gs_stMPConfigurationManager.pstMPFloatingPointer = pstMPFloatingPointer;
    MPCONFIGURATIONTABLEHEADER* pstMPConfigurationHeader =
        (MPCONFIGURATIONTABLEHEADER*)((QWORD)pstMPFloatingPointer->dwMPConfigurationTableAddress & 0xFFFFFFFF);

    // PIC 모드 지원 여부 저장
    if (pstMPFloatingPointer->vbMPFeatureByte[1] & MP_FLOATINGPOINTER_FEATUREBYTE2_PICMODE) {
        gs_stMPConfigurationManager.bUsePICMode = TRUE;
    }

    // MP 설정 테이블 헤더와 기본 MP 설정 테이블 엔트리의 시작 어드레스 설정
    gs_stMPConfigurationManager.pstMPConfigurationTableHeader = pstMPConfigurationHeader;
    gs_stMPConfigurationManager.qwBaseEntryStartAddress =
        pstMPFloatingPointer->dwMPConfigurationTableAddress + sizeof(MPCONFIGURATIONTABLEHEADER);

    // 모든 엔트리를 돌면서 프로세서의 코어 수를 계산하고 ISA 버스를 검색하여 ID를 저장
    QWORD qwEntryAddress = gs_stMPConfigurationManager.qwBaseEntryStartAddress;
    for (WORD i = 0; i < pstMPConfigurationHeader->wEntryCount; i++) {
        BYTE bEntryType = *(BYTE*)qwEntryAddress;

        kPrintf("[MP] entry %d type=%d addr=0x%X bytes=", i, bEntryType, (unsigned)qwEntryAddress);
        for (int dump = 0; dump < 16; dump++)
            kPrintf("%X ", *(BYTE*)(qwEntryAddress + dump));
        kPrintf("\n");

        kGetCh();

        switch (bEntryType) {
            // 프로세서 엔트리이면 프로세서의 수를 하나 증가시킴
        case MP_ENTRYTYPE_PROCESSOR: {
            PROCESSORENTRY* pstProcessorEntry = (PROCESSORENTRY*)qwEntryAddress;
            if (pstProcessorEntry->bCPUFlags & MP_PROCESSOR_CPUFLAGS_ENABLE) {
                gs_stMPConfigurationManager.iProcessorCount++;
            }
            qwEntryAddress += sizeof(PROCESSORENTRY);
            break;
        }
            // 버스 엔트리이면 ISA 버스인지 확인하여 저장
        case MP_ENTRYTYPE_BUS: {
            BUSENTRY* pstBusEntry = (BUSENTRY*)qwEntryAddress;
            if (kMemCmp(pstBusEntry->vcBusTypeString, MP_BUS_TYPESTRING_ISA, kStrLen(MP_BUS_TYPESTRING_ISA)) == 0) {
                gs_stMPConfigurationManager.bISABusID = pstBusEntry->bBusID;
            }
            qwEntryAddress += sizeof(BUSENTRY);
            break;
        }
            // 기타 엔트리는 무시하고 이동
        case MP_ENTRYTYPE_IOAPIC:
        case MP_ENTRYTYPE_IOINTERRUPTASSIGNMENT:
        case MP_ENTRYTYPE_LOCALINTERRUPTASSIGNMENT:
        default:
            qwEntryAddress += 8;
            break;
        }
    }
    return TRUE;
}

/**
 * MP 설정 테이블을 관리하는 자료구조를 반환
 */
MPCONFIGRUATIONMANAGER* kGetMPConfigurationManager(void) { return &gs_stMPConfigurationManager; }

/**
 * 프로세서 또는 코어의 개수를 반환
 */
int kGetProcessorCount(void) {
    // MP 설정 테이블이 없을 수도 있으므로, 0으로 설정된 경우 1을 반환
    if (gs_stMPConfigurationManager.iProcessorCount == 0) {
        return -1;
    }
    return gs_stMPConfigurationManager.iProcessorCount;
}
