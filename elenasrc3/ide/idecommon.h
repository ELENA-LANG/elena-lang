//---------------------------------------------------------------------------
//		E L E N A   P r o j e c t:  ELENA IDE
//                     IDE common classes header File
//                                             (C)2021-2026, by Aleksey Rakov
//---------------------------------------------------------------------------

#ifndef IDECOMMON_H
#define IDECOMMON_H

#include "elena.h"
#include "guieditor.h"
#include "ldebugger/ldbg_common.h"

namespace elena_lang
{
   constexpr auto PLATFORM_CATEGORY                   = "configuration/platform";
   constexpr auto NAMESPACE_CATEGORY                  = "configuration/project/namespace";
   constexpr auto TEMPLATE_CATEGORY                   = "configuration/project/template";
   constexpr auto OPTIONS_CATEGORY                    = "configuration/project/options";
   constexpr auto TARGET_CATEGORY                     = "configuration/project/executable";
   constexpr auto FILE_CATEGORY                       = "configuration/files/module/file";
   constexpr auto FORWARD_CATEGORY                    = "configuration/forwards/forward";

   constexpr auto TARGET_SUB_CATEGORY                 = "project/executable";
   constexpr auto TEMPLATE_SUB_CATEGORY               = "project/template";
   constexpr auto NAMESPACE_SUB_CATEGORY              = "project/namespace";
   constexpr auto OPTIONS_SUB_CATEGORY                = "project/options";
   constexpr auto OUTPUT_SUB_CATEGORY                 = "project/output";
   constexpr auto STRICT_TYPE_SETTING                 = "project/stricttype";

   constexpr auto PROFILE_CATEGORY                    = "/profile";

   constexpr auto MODULE_CATEGORY                     = "files/*";
   constexpr auto REFERENCE_CATEGORY                  = "references/*";

   constexpr auto FORWARDS_CATEGORY                   = "forwards/*";
   constexpr auto FORWARDS_CATEGORY_ROOT              = "/forwards";

   constexpr auto WIN_X86_KEY                         = "Win_x86";
   constexpr auto WIN_X86_64_KEY                      = "Win_x64";
   constexpr auto LINUX_X86_KEY                       = "Linux_I386";
   constexpr auto LINUX_X86_64_KEY                    = "Linux_AMD64";
   constexpr auto LINUX_PPC64le_KEY                   = "Linux_PPC64le";
   constexpr auto LINUX_ARM64_KEY                     = "Linux_ARM64";

   constexpr auto FREEBSD_X86_64_KEY                  = "FreeBSD_AMD64";

   constexpr auto ERROR_RUN_NEED_TARGET               = 0x0001;
   constexpr auto ERROR_DEBUG_FILE_NOT_FOUND_COMPILE  = 0x0002;
   constexpr auto ERROR_RUN_NEED_RECOMPILE            = 0x0003;
   constexpr auto DEBUGGER_STOPPED                    = 0x0004;

   // --- Event IDs ---
   // NOTE : the generic notifications must be less than 0x100
   constexpr int EVENT_TEXTVIEW_MODEL_CHANGED         = 0x0001;
   constexpr int EVENT_TEXTFRAME_SELECTION_CHANGED    = 0x0002;
   constexpr int EVENT_STARTUP                        = 0x0003;
   constexpr int EVENT_LAYOUT                         = 0x0004;
   constexpr int EVENT_PROJECTVIEW_SELECTION_CHANGED  = 0x0005;
   constexpr int EVENT_COMPILATION_END                = 0x0006;
   constexpr int EVENT_ERRORLIST_SELECTION            = 0x0007;
   constexpr int EVENT_TEXT_CONTEXTMENU               = 0x0008;
   constexpr int EVENT_BROWSE_CONTEXT                 = 0x0009;
   constexpr int EVENT_TEXT_MARGINLICK                = 0x000A;
   constexpr int EVENT_CALLSTACK_SELECTION            = 0x000B;

   // --- Event Statuses ---
   constexpr int STATUS_NONE                          = 0x0000;
   constexpr int STATUS_DOC_READY                     = 0x0001;
   constexpr int STATUS_STATUS_CHANGED                = 0x0002;
   constexpr int STATUS_PROJECT_CHANGED               = 0x0004;
   constexpr int STATUS_FRAME_VISIBILITY_CHANGED      = 0x0108;
   constexpr int STATUS_FRAME_CHANGED                 = 0x0010;
   constexpr int STATUS_DEBUGGER_NOSOURCE             = 0x0020;
   constexpr int STATUS_DEBUGGER_STOPPED              = 0x0040;
   constexpr int STATUS_DEBUGGER_STEP                 = 0x0080;
   constexpr int STATUS_LAYOUT_CHANGED                = 0x0100;
   constexpr int STATUS_COMPILING                     = 0x0200;
   constexpr int STATUS_PROJECT_REFRESH               = 0x0400;
   constexpr int STATUS_WITHERRORS                    = 0x0800;
   constexpr int STATUS_DEBUGGER_RUNNING              = 0x1000;
   constexpr int STATUS_DEBUGGER_FINISHED             = 0x2000;
   constexpr int STATUS_FRAME_ACTIVATE                = 0x4000;
   constexpr int STATUS_COLORSCHEME_CHANGED           = 0x8000;

   constexpr int NOTIFY_DEBUGGER_RESULT                  = 6;
   constexpr int NOTIFY_ERROR_SEL                        = 7;
   constexpr int NOTIFY_COMPILATION_RESULT               = 8;
   constexpr int NOTIFY_SHOW_RESULT                      = 9;
   constexpr int NOTIFY_DEBUG_CHANGE                     = 12;
   constexpr int NOTIFY_IDE_CHANGE                       = 13;
   constexpr int NOTIFY_ONSTART                          = 14;
   constexpr int NOTIFY_REFRESH                          = 15;
   constexpr int NOTIFY_DEBUG_START                      = 16;
   constexpr int NOTIFY_DEBUG_CONTEXT_EXPANDED           = 17;
   constexpr int NOTIFY_DEBUG_LOAD                       = 18;
   constexpr int NOTIFY_DEBUG_NOSOURCE                   = 19;
   constexpr int NOTIFY_DEBUG_RUNNING                    = 20;

   // --- PathSettings ---
   struct PathSettings
   {
      PathString appPath;
   };

   // --- IDEStatus ---
   enum class IDEStatus
   {
      Empty                = 0,
      Ready                = 1,
      AutoRecompiling      = 3,
      Compiling            = 4,
      CompiledSuccessfully = 5,
      CompiledWithWarnings = 6,
      CompiledWithErrors   = 7,
      Broken               = 8,
      DebuggerStopped      = 9,
      Running              = 10,
      Stopped              = 11,
   };

   inline bool testIDEStatus(IDEStatus value, IDEStatus mask)
   {
      return test((int)value, (int)mask);
   }

   // --- ProcessListenerBase --
   class ProcessListenerBase
   {
   public:
      virtual void onOutput(const char* s) = 0;
      virtual void onErrorOutput(const char* s) = 0;
      virtual void afterExecution(int exitCode, int extraArg) = 0;
   };

   typedef List<ProcessListenerBase*> ProcessListeners;

   // --- ProcessBase --
   class ProcessBase
   {
   protected:
      ProcessListeners _listeners;

   public:
      void attachListener(ProcessListenerBase* listener)
      {
         _listeners.add(listener);
      }

      virtual bool start(path_t path, path_t commandLine, path_t curDir, bool readOnly, int extraArg) = 0;
      virtual void stop(int exitCode) = 0;

      virtual bool write(const char* line, size_t length) = 0;
      virtual bool write(text_c ch) = 0;

      ProcessBase()
         : _listeners(nullptr)
      {

      }
   };

   struct MessageLogInfo
   {
      path_t path;
      int    row = 0;
      int    column = 0;
   };

   class ErrorLogBase
   {
   public:
      virtual void addMessage(text_str message, text_str file, text_str row, text_str col) = 0;

      virtual MessageLogInfo getMessage(int index) = 0;

      virtual void clearMessages() = 0;
   };

   // --- ContextBrowserModel ---
   struct ContextBrowserModel
   {
      bool hexadecimalMode;

      ContextBrowserModel()
      {
         hexadecimalMode = false;
      }
   };

   // --- ContextBrowserBase ---

   struct WatchContext
   {
      void*   root;
      addr_t  address;
   };

   typedef CachedList<void*, 20> WatchItems;

   class ContextSourceBase
   {
   public:
      virtual size_t getArrayLength(addr_t address) = 0;

      virtual unsigned char  getBYTE(addr_t address) = 0;
      virtual char           getSBYTE(addr_t address) = 0;
      virtual short          getSHORT(addr_t address) = 0;
      virtual unsigned short getUSHORT(addr_t address) = 0;
      virtual int            getINT(addr_t address) = 0;
      virtual unsigned int   getUINT(addr_t address) = 0;
      virtual long long      getLONG(addr_t address) = 0;
      virtual unsigned long long getULONG(addr_t address) = 0;
      virtual double        getFLOAT64(addr_t address) = 0;
      virtual float         getFLOAT32(addr_t address) = 0;
   };

   class ContextBrowserBase
   {
   public:
      enum class NumberType
      {
         BYTE,
         SBYTE,
         SHORT,
         USHORT,
         INT,
         UINT,
         LONG,
         ULONG,
         FLOAT64,
         FLOAT32,
      };

   protected:
      ContextBrowserModel* _model;

      virtual void* findWatchNodeStartingWith(WatchContext* root, ustr_t name) = 0;
      virtual void editWatchNode(void* item, ustr_t name, ustr_t className, addr_t address) = 0;
      virtual void* addWatchNode(void* parentItem, ustr_t name, ustr_t className, addr_t address) = 0;

      virtual void clearNode(void* item) = 0;
      virtual void populateNode(void* item, ustr_t value) = 0;

      void readNumber(ContextSourceBase* source, addr_t address, NumberType type, IdentifierString& value);

      size_t getArrayLength(ContextSourceBase* source, addr_t address, NumberType type);

   public:
      virtual bool checkItemCaption(void* item, ustr_t name, bool exactMatch) = 0;
      virtual void* getParentItem(void* item) = 0;

      virtual void clearRootNode() = 0;
      virtual void expandRootNode() = 0;

      virtual void expandNode(size_t param) = 0;

      virtual void refreshCurrentNode() = 0;

      virtual void* addOrUpdate(WatchContext* root, ustr_t name, ustr_t className);

      virtual void* addOrUpdateNumber(WatchContext* context, ustr_t variableName, ContextSourceBase* source, NumberType type);
      virtual void* addOrUpdateNumberArray(WatchContext* context, ustr_t variableName, ContextSourceBase* source, NumberType type);
      virtual void populateNumber(WatchContext* context, ContextSourceBase* source, NumberType type);

      virtual void populateValue(WatchContext* context, const char* value);

      virtual void removeUnused(WatchItems& refreshedItems) = 0;

      virtual void populateString(WatchContext* root, const char* value);
      virtual void populateWideString(WatchContext* root, const wide_c* value);

      //virtual void browse() = 0;
   };

   // --- CallstackBase ---

   class CallstackBase
   {
   public:
      virtual void write(ustr_t moduleName, ustr_t className, ustr_t methodName, ustr_t path, int col, int row, addr_t address) = 0;
      virtual void write(size_t address) = 0;

      virtual void clear() = 0;

      virtual MessageLogInfo getMessage(int index) = 0;
   };

   // --- MessageLogBase ---
   class MessageLogBase
   {
   public:
      typedef void(*SelectionEventInvoker)(NotifierBase*, int);

   protected:
      typedef Map<int, MessageLogInfo> MessageList;
      typedef List<path_t, freepath>   Paths;

      MessageList             _list;
      Paths                   _paths;
      NotifierBase*           _notifier;
      SelectionEventInvoker   _invoker;

   public:
      void addLog(int index, path_t file, int row, int col)
      {
         path_t pathStr = _paths.retrieve<path_t>(file, [](path_t arg, path_t current)
            {
               return current.compare(arg);
            });

         if (pathStr.empty()) {
            pathStr = file.clone();

            _paths.add(pathStr);
         }

         _list.add(index, { pathStr, row, col });
      }

      void clearLog()
      {
         _list.clear();
         _paths.clear();
      }

      MessageLogBase(NotifierBase* notifier, SelectionEventInvoker invoker)
         : _list({}), _paths(nullptr)
      {
         _notifier = notifier;
         _invoker = invoker;
      }
   };

   // --- DebugControllerBase ---
   constexpr auto DEBUG_CLOSE = 0;
   constexpr auto DEBUG_SUSPEND = 1;
   constexpr auto DEBUG_RESUME = 2;
   constexpr auto DEBUG_ACTIVE = 3;
   constexpr auto MAX_DEBUG_EVENT = 4;

   class DebugControllerBase
   {
   public:
      virtual void debugThread() = 0;
   };

   struct StartUpSettings
   {
      bool withExplicitConsole;
      bool includeAppPath2Paths;  // applicable only for Windows
   };

   // --- DebugProcessBase ---
   class IDEDebugProcessBase : public DebugProcessBase, public ContextSourceBase
   {
   public:
      virtual bool startThread(DebugControllerBase* controller) = 0;
      virtual bool startProgram(path_t exePath, path_t cmdLine, path_t appPath, StartUpSettings& startUpSettings) = 0;

      virtual void activate() = 0;
      virtual void run() = 0;
      virtual bool proceed(int timeout) = 0;
      virtual void stop() = 0;
      virtual void reset() = 0;

      virtual void setStepMode() = 0;
      virtual void resetStepMode() = 0;

      virtual DebugProcessException* Exception() = 0;
      virtual void resetException() = 0;

      virtual void initEvents() = 0;
      virtual void setEvent(int event) = 0;
      virtual void resetEvent(int event) = 0;
      virtual bool waitForEvent(int event, int timeout) = 0;
      virtual int waitForAnyEvent() = 0;
      virtual void clearEvents() = 0;

      virtual bool isStarted() = 0;
      virtual bool isTrapped() = 0;
      virtual bool isInitBreakpoint() = 0;

      virtual void initHook() = 0;

      virtual int getDataOffset() = 0;

      virtual addr_t getBaseAddress() = 0;
      virtual void* getState() = 0;

      virtual void* retrieveState(addr_t address) = 0;

      //virtual addr_t getMemoryPtr(addr_t address) = 0;

      virtual addr_t getFrame() = 0;
      virtual addr_t getIP() = 0;

      virtual addr_t getStackItem(int index, disp_t offset = 0) = 0;
      virtual addr_t getStackItemAddress(disp_t disp) = 0;

      virtual addr_t getField(addr_t address, int index) = 0;
      virtual addr_t getFieldAddress(addr_t address, disp_t disp) = 0;

      virtual addr_t getClassVMT(addr_t address) = 0;
      virtual ref_t getClassFlags(addr_t vmtAddress) = 0;

      virtual void addBreakpoint(addr_t address) = 0;
      virtual void removeBreakpoint(addr_t address) = 0;

      virtual addr_t findEntryPoint(path_t programPath) = 0;
      virtual bool findSignature(StreamReader& reader, char* signature, pos_t length) = 0;
   };

   class PathHelperBase
   {
   public:
      virtual void makePathRelative(PathString& path, path_t rootPath) = 0;
   };

   struct Breakpoint
   {
      int              row;
      IdentifierString source;
      IdentifierString module;
      void*            param;

      Breakpoint(int row, ustr_t source, ustr_t module)
         : row(row), source(source), module(module), param(nullptr)
      {
      }
   };

   struct GUISettinngs
   {
      bool withTabAboverscore;
      bool withHighlighting;
      bool withLargeToolbar;
   };

   // --- GUIFactory ---
   class GUIFactoryBase
   {
   public:
      virtual void reloadStyles(TextViewModelBase* model) = 0;

      virtual GUIApp* createApp() = 0;
      virtual GUIControlBase* createMainWindow(NotifierBase* notifier, ProcessBase* outputProcess,
         ProcessBase* vmConsoleProcess) = 0;
   };

   // --- SelectionEvent ---
   class SelectionEvent : public EventBase
   {
      int _eventId;
      int _index;

   public:
      int eventId() override;

      int Index() { return _index; }

      SelectionEvent(int id, int index);
   };

   // --- CompletionEvent ---
   class CompletionEvent : public EventBase
   {
      int _eventId;
      int _exitCode;
      int _postpinedAction;

   public:
      int eventId() override;

      int ExitCode() { return _exitCode; }

      int PostpinedAction() { return _postpinedAction; }

      CompletionEvent(int id, int exitCode, int postpinedAction);
   };

   // --- ParamSelectionEvent ---
   class ParamSelectionEvent : public EventBase
   {
      int    _eventId;
      size_t _param;

   public:
      int eventId() override;

      size_t Param() { return _param; }

      ParamSelectionEvent(int id, size_t param);
   };

   // --- BrowseEvent ---
   class BrowseEvent : public EventBase
   {
      int    _eventId;
      size_t _item;
      size_t _param;

   public:
      int eventId() override { return _eventId; }

      size_t Item() { return _item; }

      size_t Param() { return _param; }

      BrowseEvent(int id, size_t item, size_t param);
   };

   // --- LayoutEvent ---
   class LayoutEvent : public EventBase
   {
   public:
      int eventId() override;

      LayoutEvent(int status);
   };

   // --- ContextMenuEvent ---
   class ContextMenuEvent : public EventBase
   {
      int _eventId;
      int  _x, _y;
      bool _hasSelection;

   public:
      int eventId() override;

      int X() { return _x; }
      int Y() { return _y; }
      bool HasSelection() { return _hasSelection; }

      ContextMenuEvent(int id, int x, int y, bool hasSelection);
   };

   // --- StartUpEvent ---
   class StartUpEvent : public EventBase
   {
   public:
      int eventId() override;

      StartUpEvent(int status);
   };

   // --- SimpleEvent ---
   class SimpleEvent : public EventBase
   {
      int _eventId;

   public:
      int eventId() override;

      SimpleEvent(int eventId);
   };

   // --- TextViewModelEvent ---
   struct TextViewModelEvent : public EventBase
   {
   public:
      DocumentChangeStatus changeStatus;

      int eventId() override;

      TextViewModelEvent(int status, DocumentChangeStatus changeStatus)
         : EventBase(status), changeStatus(changeStatus)
      {
      }
   };

}

#endif
