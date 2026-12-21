//---------------------------------------------------------------------------
//		E L E N A   P r o j e c t:  ELENA IDE
//                     WinAPI IDE Debug Context Browser Implementation File
//                                             (C)2022-2026, by Aleksey Rakov
//---------------------------------------------------------------------------

#include "wincontextbrowser.h"
// --------------------------------------------------------------------------
#include <tchar.h>
#include "elena.h"

using namespace elena_lang;

constexpr auto CAPTION_LEN = 512;

typedef String<text_t, CAPTION_LEN> CaptrionString;

// --- ContextBrowser --

ContextBrowser :: ContextBrowser(ContextBrowserModel* model, int width, int height, NotifierBase* notifier,
   BrowseEventInvoker browseInvoker)
   : TreeView(width, height, notifier, false, nullptr, false), _rootItem(nullptr)
{
   _browseInvoker = browseInvoker;
   _model = model;
}

HWND ContextBrowser :: createControl(HINSTANCE instance, ControlBase* owner)
{
   HWND h = TreeView::createControl(instance, owner);

   _rootItem = insertTo(nullptr, _T("[auto]"), 0, true);

   return h;
}

void* ContextBrowser :: findWatchNodeStartingWith(WatchContext* context, ustr_t name)
{
   WideMessage wideName(name);
   size_t nameLen = wideName.length();

   text_c caption[CAPTION_LEN];

   TreeViewItem parent = context->root ? (TreeViewItem)context->root : _rootItem;

   TreeViewItem item = getChild(parent);
   while (item != nullptr) {
      if (getParam(item) == context->address) {
         size_t len = readCaption(item, caption, CAPTION_LEN);

         if (nameLen < len && wstr_t(caption).compareSub(*wideName, 0, nameLen)
            && caption[nameLen] == ' ')
         {
            return item;
         }
      }

      item = getNext(item);
   }

   return nullptr;
}

inline void formatCaption(WideMessage& retVal, ustr_t name, ustr_t className, addr_t address)
{
   retVal.appendUstr(name);
   if (!address) {
      retVal.appendUstr(" = <nil>");
   }
   else if (className.empty()) {
      retVal.appendUstr(" = <unknown>");
   }
   //else if (className[0] == '<') {
   //   retVal.appendUstr(" = ");
   //   retVal.appendUstr(className);
   //}
   else {
      retVal.appendUstr(" = {");
      retVal.appendUstr(className);
      retVal.appendUstr("}");
   }
}

void* ContextBrowser :: addWatchNode(void* parentItem, ustr_t name, ustr_t className, addr_t address)
{
   TreeViewItem parent = parentItem ? (TreeViewItem)parentItem : _rootItem;

   WideMessage caption;
   formatCaption(caption, name, className, address);

   return insertTo(parent, *caption, address, true);
}

void ContextBrowser :: editWatchNode(void* item, ustr_t name, ustr_t className, addr_t address)
{
   WideMessage caption;
   formatCaption(caption, name, className, address);

   setCaption((TreeViewItem)item, (wchar_t*)caption.str(), caption.length());
}

void ContextBrowser :: clearNode(void* item)
{
   clear((TreeViewItem)item);
}

void ContextBrowser :: populateNode(void* item, ustr_t value)
{
   String<text_c, CAPTION_LEN> caption;
   size_t len = readCaption((TreeViewItem)item, (wchar_t*)caption.str(), CAPTION_LEN);

   // cut the value from the caption if any
   bool renamed = false;
   wstr_t s = caption.str();
   if (s.findStr(L" = {", NOTFOUND_POS) == NOTFOUND_POS) {
      wstr_t type = s + s.find('{');

      pos_t pos = s.find('=');
      size_t len = CAPTION_LEN;
      type.copyTo((wchar_t*)caption.str() + pos + 2, len);
      caption[len + pos + 2] = 0;
      renamed = true;
   }

   WideMessage wideValue(value);
   if (s.length() + value.length() > CAPTION_LEN) {
      if (renamed)
         setCaption((TreeViewItem)item, (wchar_t*)caption.str(), caption.length());

      insertTo((TreeViewItem)item, *wideValue, 0, false);
   }
   else {
      pos_t pos = s.find('{');

      if (pos != NOTFOUND_POS)
         caption.insert(*wideValue, pos);
         //StrUtil::insert(caption, pos, value.length(), wideValue.str());

      setCaption((TreeViewItem)item, (wchar_t*)caption.str(), caption.length());
   }

}

void ContextBrowser :: expandRootNode()
{
   expand(_rootItem);
}

void ContextBrowser :: clearRootNode()
{
   clearNode(_rootItem);
}

void ContextBrowser :: removeUnused(WatchItems& refreshedItems)
{
   TreeViewItem current = getChild(_rootItem);
   while (current != nullptr) {
      bool found = false;
      for (int i = 0; i < refreshedItems.count_int(); i++) {
         if (refreshedItems.get(i) == current) {
            found = true;
            break;
         }
      }
      if (!found) {
         TreeViewItem unused = current;
         current = getNext(current);

         remove(unused);
      }
      else current = getNext(current);
   }
}

void ContextBrowser :: onItemExpand(TreeViewItem item)
{
   _browseInvoker(_notifier, (size_t)item, getParam(item));
}

void ContextBrowser :: expandNode(size_t param)
{
   expand((TreeViewItem)param);
}

void ContextBrowser :: refreshCurrentNode()
{
   TreeViewItem current = getCurrent();

   if (current == _rootItem) {
      _browseInvoker(_notifier, 0, 0);
   }
   else _browseInvoker(_notifier, (size_t)current, getParam(current));
}

bool ContextBrowser :: checkItemCaption(void* item, ustr_t value, bool exactMatch)
{
   String<text_c, CAPTION_LEN> caption;
   size_t len = readCaption((TreeViewItem)item, (wchar_t*)caption.str(), CAPTION_LEN);

   WideMessage wideValue(value);

   if (exactMatch) {
      return (*wideValue).compare(caption.str());
   }
   else return wstr_t(caption.str()).startsWith(*wideValue);
}

void* ContextBrowser :: getParentItem(void* item)
{
   return item != nullptr ? getParent((TreeViewItem)item) : nullptr;
}

