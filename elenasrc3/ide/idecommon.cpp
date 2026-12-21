//---------------------------------------------------------------------------
//		E L E N A   P r o j e c t:  ELENA IDE
//                     IDE common classes body File
//                                             (C)2021-2026, by Aleksey Rakov
//---------------------------------------------------------------------------

#include "idecommon.h"
#include "ideview.h"

using namespace elena_lang;

// --- ContextBrowserBase ---

void ContextBrowserBase :: readNumber(ContextSourceBase* source, addr_t address, NumberType type, IdentifierString& value)
{
   switch (type) {
      case NumberType::BYTE:
      {
         unsigned char b = source->getBYTE(address);
         if (_model->hexadecimalMode) {
            value.appendHex(b);
         }
         else value.appendInt(b);
         break;
      }
      case NumberType::SBYTE:
      {
         char b = source->getBYTE(address);
         if (_model->hexadecimalMode) {
            value.appendHex(b);
         }
         else value.appendInt(b);
         break;
      }
      case NumberType::SHORT:
      {
         short s = source->getSHORT(address);
         if (_model->hexadecimalMode) {
            value.appendHex(s);
         }
         else value.appendInt(s);
         break;
      }
      case NumberType::USHORT:
      {
         unsigned short s = source->getUSHORT(address);
         if (_model->hexadecimalMode) {
            value.appendHex(s);
         }
         else value.appendInt(s);
         break;
      }
      case NumberType::INT:
      {
         int n = source->getINT(address);
         if (_model->hexadecimalMode) {
            value.appendHex(n);
         }
         else value.appendInt(n);
         break;
      }      
      case NumberType::UINT:
      {
         unsigned int n = source->getUINT(address);
         if (_model->hexadecimalMode) {
            value.appendHex(n);
         }
         else value.appendUInt(n);
         break;
      }
      case NumberType::LONG:
      {
         long long l = source->getLONG(address);
         if (_model->hexadecimalMode) {
            value.appendLongHex(l);
            value.append('h');
         }
         else value.appendLong(l);
      }
      case NumberType::ULONG:
      {
         unsigned long long l = source->getULONG(address);
         if (_model->hexadecimalMode) {
            value.appendLongHex(l);
            value.append('h');
         }
         else value.appendULong(l);
      }
      case NumberType::FLOAT64:
      {
         double d = source->getFLOAT64(address);
         value.appendDouble(d);
      }
      case NumberType::FLOAT32:
      {
         float f = source->getFLOAT32(address);
         value.appendFloat(f);
      }
      default:
         value.append("{unknown}");
         break;
   }
}

inline ustr_t getNumberName(ContextBrowserBase::NumberType type)
{
   switch (type) {
      case ContextBrowserBase::NumberType::BYTE:
         return "<byte>";
      case ContextBrowserBase::NumberType::SBYTE:
         return "<sbyte>";
      case ContextBrowserBase::NumberType::SHORT:
         return "<short>";
      case ContextBrowserBase::NumberType::USHORT:
         return "<ushort>";
      case ContextBrowserBase::NumberType::INT:
         return "<int>";
      case ContextBrowserBase::NumberType::UINT:
         return "<uint>";
      case ContextBrowserBase::NumberType::LONG:
         return "<long>";
      case ContextBrowserBase::NumberType::ULONG:
         return "<ulong>";
      case ContextBrowserBase::NumberType::FLOAT64:
         return "<double>";
      case ContextBrowserBase::NumberType::FLOAT32:
         return "<float>";
      default:
         return "<unknown>";
   }
}

inline ustr_t getNumberArrayName(ContextBrowserBase::NumberType type)
{
   switch (type) {
      case ContextBrowserBase::NumberType::BYTE:
         return "<bytearray>";
      case ContextBrowserBase::NumberType::SBYTE:
         return "<sbytearray>";
      case ContextBrowserBase::NumberType::SHORT:
         return "<shortarray>";
      case ContextBrowserBase::NumberType::USHORT:
         return "<ushortarray>";
      case ContextBrowserBase::NumberType::INT:
         return "<intarray>";
      case ContextBrowserBase::NumberType::UINT:
         return "<uintarray>";
      case ContextBrowserBase::NumberType::LONG:
         return "<longarray>";
      case ContextBrowserBase::NumberType::ULONG:
         return "<ulongarray>";
      case ContextBrowserBase::NumberType::FLOAT64:
         return "<doublearray>";
      case ContextBrowserBase::NumberType::FLOAT32:
         return "<floatarray>";
      default:
         return "<unknown>";
   }
}

inline size_t getSize(ContextBrowserBase::NumberType type)
{
   switch (type) {
      case ContextBrowserBase::NumberType::BYTE:
      case ContextBrowserBase::NumberType::SBYTE:
         return 1;
      case ContextBrowserBase::NumberType::SHORT:
      case ContextBrowserBase::NumberType::USHORT:
         return 2;
      case ContextBrowserBase::NumberType::INT:
      case ContextBrowserBase::NumberType::UINT:
      case ContextBrowserBase::NumberType::FLOAT32:
         return 4;
      case ContextBrowserBase::NumberType::LONG:
      case ContextBrowserBase::NumberType::ULONG:
      case ContextBrowserBase::NumberType::FLOAT64:
         return 8;
      default:
         return 0;
   }
}

void* ContextBrowserBase :: addOrUpdateNumber(WatchContext* context, ustr_t variableName, ContextSourceBase* source, NumberType type)
{
   IdentifierString value;
   readNumber(source, context->address, type, value);

   void* item = findWatchNodeStartingWith(context, variableName);
   if (item != nullptr) {
      editWatchNode(item, variableName, getNumberName(type), context->address);
   }
   else item = addWatchNode(context->root, variableName, getNumberName(type), context->address);

   WatchContext dwordContext = { item };

   populateValue(&dwordContext, *value);

   return item;
}

void ContextBrowserBase :: populateNumber(WatchContext* context, ContextSourceBase* source, NumberType type)
{
   IdentifierString value;
   readNumber(source, context->address, type, value);

   clearNode(context->root);
   populateNode(context->root, *value);
}

size_t ContextBrowserBase :: getArrayLength(ContextSourceBase* source, addr_t address, NumberType type)
{
   size_t size = 0;
   switch (type) {
      case ContextBrowserBase::NumberType::BYTE:
      case ContextBrowserBase::NumberType::SBYTE:
         size = source->getArrayLength(address);
         break;
      case ContextBrowserBase::NumberType::SHORT:
      case ContextBrowserBase::NumberType::USHORT:
         size = source->getArrayLength(address) >> 1;
         break;
      case ContextBrowserBase::NumberType::INT:
      case ContextBrowserBase::NumberType::UINT:
      case ContextBrowserBase::NumberType::FLOAT32:
         size = source->getArrayLength(address) >> 2;
         break;
      case ContextBrowserBase::NumberType::LONG:
      case ContextBrowserBase::NumberType::ULONG:
      case ContextBrowserBase::NumberType::FLOAT64:
         size = source->getArrayLength(address) >> 3;
         break;
      default:
         break;
   }

   return _min(size, 100);
}

void* ContextBrowserBase :: addOrUpdateNumberArray(WatchContext* arrayContext, ustr_t variableName, ContextSourceBase* source, NumberType type)
{
   size_t length = getArrayLength(source, arrayContext->address, type);

   void* item = addOrUpdate(arrayContext, variableName, getNumberArrayName(type));

   IdentifierString value;
   for (size_t i = 0; i < length; i++) {
      value.copy("[");
      value.appendInt((int)i);
      value.append("]");

      WatchContext context = { item, arrayContext->address + i * getSize(type) };
      addOrUpdateNumber(&context, *value, source, type);
   }

   return item;
}

void ContextBrowserBase :: populateValue(WatchContext* context, const char* value)
{
   clearNode(context->root);
   populateNode(context->root, value);
}

void* ContextBrowserBase :: addOrUpdate(WatchContext* context, ustr_t variableName, ustr_t className)
{
   void* item = findWatchNodeStartingWith(context, variableName);
   if (item != nullptr) {
      clearNode(item);

      editWatchNode(item, variableName, className, context->address);
   }
   else item = addWatchNode(context->root, variableName, className, context->address);

   return item;
}

void ContextBrowserBase :: populateString(WatchContext* context, const char* value)
{
   clearNode(context->root);
   populateNode(context->root, value);
}

void ContextBrowserBase::populateWideString(WatchContext* context, const wide_c* value)
{
   clearNode(context->root);

   IdentifierString s(value);
   populateNode(context->root, *s);
}

// --- SelectionEvent ---

SelectionEvent :: SelectionEvent(int id, int index)
   : EventBase(0), _eventId(id), _index(index)
{
}

int SelectionEvent :: eventId()
{
   return _eventId;
}

// --- CompletionEvent ---

CompletionEvent :: CompletionEvent(int id, int exitCode, int postpinedAction)
   : EventBase(0), _eventId(id), _exitCode(exitCode), _postpinedAction(postpinedAction)
{
}

int CompletionEvent :: eventId()
{
   return _eventId;
}

// --- ParamSelectionEvent ---

ParamSelectionEvent :: ParamSelectionEvent(int id, size_t param)
   : EventBase(0), _eventId(id), _param(param)
{
}

int ParamSelectionEvent :: eventId()
{
   return _eventId;
}

// --- BrowseEvent ---

BrowseEvent :: BrowseEvent(int id, size_t item, size_t param)
   : EventBase(0), _eventId(id), _item(item), _param(param)
{
}

// --- LayoutEvent ---

LayoutEvent::LayoutEvent(int status)
   : EventBase(status)
{
}

int LayoutEvent::eventId()
{
   return EVENT_LAYOUT;
}

// --- StartUpEvent ---

StartUpEvent::StartUpEvent(int status)
   : EventBase(status)
{
}

int StartUpEvent::eventId()
{
   return EVENT_STARTUP;
}

// --- TextViewModelEvent ---

int TextViewModelEvent::eventId()
{
   return EVENT_TEXTVIEW_MODEL_CHANGED;
}

// --- ContextMenuEvent ---

ContextMenuEvent :: ContextMenuEvent(int id, int x, int y, bool hasSelection)
   : EventBase(0), _eventId(id), _x(x), _y(y), _hasSelection(hasSelection)
{
}

int ContextMenuEvent :: eventId()
{
   return _eventId;
}

// --- SimpleEvent ---

SimpleEvent :: SimpleEvent(int id)
   : EventBase(0)
{
   _eventId = id;
}

int SimpleEvent :: eventId()
{
   return _eventId;
}

