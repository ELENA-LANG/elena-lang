//---------------------------------------------------------------------------
//		E L E N A   P r o j e c t:  ELENA Engine
//               
//		This file contains the Win32 Debugger Adapter class header
//                                             (C)2021-2026, by Aleksey Rakov
//---------------------------------------------------------------------------

#ifndef WIN32DEBUGADAPTER_H
#define WIN32DEBUGADAPTER_H

#include "idecommon.h"
#include "ldebugger/windows/win32debugprocess.h"
#include "windows/winevents.h"

namespace elena_lang
{
   // --- DebugEventManager ---
   typedef EventManager<int, MAX_DEBUG_EVENT> DebugEventManager;

   // --- Win32DebugAdapter ---
   class Win32DebugAdapter : public IDEDebugProcessBase
   {
      Win32DebugProcess       _debugProcess;
      DebugEventManager       _events;

      DebugProcessException   _exception;

      DWORD                   _threadId;

   public:
      void initEvents() override
      {
         _events.init(DEBUG_ACTIVE);
      }
      void setEvent(int event) override
      {
         _events.setEvent(event);
      }
      void resetEvent(int event) override
      {
         _events.resetEvent(event);
      }
      int waitForAnyEvent() override
      {
         return _events.waitForAnyEvent();
      }
      bool waitForEvent(int event, int timeout) override
      {
         return _events.waitForEvent(event, timeout);
      }
      void clearEvents() override
      {
         _events.close();
      }

      void resetException() override;

      DebugProcessException* Exception() override
      {
         auto debugException = _debugProcess.getException();
         if (debugException) {
            _exception.address = debugException->address;
            _exception.code = debugException->code;

            return &_exception;
         }

         return nullptr;
      }

      bool isStarted() override
      {
         return _debugProcess.isStarted();
      }

      bool isTrapped() override
      {
         return _debugProcess.isTrapped();
      }

      bool isInitBreakpoint() override;

      void initHook() override 
      { 
         _debugProcess.initHook(); 
      }

      addr_t findEntryPoint(path_t programPath) override;

      bool findSignature(StreamReader& reader, char* signature, pos_t length) override;

      bool startProgram(path_t exePath, path_t cmdLine, path_t appPath, StartUpSettings& startUpSettings) override;

      bool proceed(int timeout) override;
      void run() override;
      void stop() override;
      void reset() override;
      void activate() override;

      void setStepMode() override;
      void resetStepMode() override;

      bool startThread(DebugControllerBase* controller) override;

      int getDataOffset() override;

      addr_t getBaseAddress() override;
      void* getState() override;

      void* retrieveState(addr_t addess) override;

      ref_t getClassFlags(addr_t vmtAddress) override;

      addr_t getClassVMT(addr_t address) override;
      addr_t getStackItem(int index, disp_t offset = 0) override;
      addr_t getStackItemAddress(disp_t disp) override;

      addr_t getField(addr_t address, int index) override;
      addr_t getFieldAddress(addr_t address, disp_t disp) override;

      addr_t getFrame() override;
      addr_t getIP() override;

      //addr_t getMemoryPtr(addr_t address) override;
      unsigned char getBYTE(addr_t address) override;
      char getSBYTE(addr_t address) override;
      short getSHORT(addr_t address) override;
      unsigned short getUSHORT(addr_t address) override;
      int getINT(addr_t address) override;
      unsigned int getUINT(addr_t address) override;      
      long long getLONG(addr_t address) override;
      unsigned long long getULONG(addr_t address) override;

      double getFLOAT64(addr_t address) override;
      float getFLOAT32(addr_t address) override;

      size_t getArrayLength(addr_t address) override;

      void setBreakpoint(addr_t address, bool withStackLevelControl) override;
      void addBreakpoint(addr_t address) override;
      void removeBreakpoint(addr_t address) override;

      void addStep(addr_t address, void* current) override;

      bool readDump(addr_t address, char* s, pos_t length);

      Win32DebugAdapter();
   };
}

#endif // WIN32DEBUGADAPTER_H
