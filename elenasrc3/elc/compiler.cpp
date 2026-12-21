//---------------------------------------------------------------------------
//		E L E N A   P r o j e c t:  ELENA Compiler
//
//		This file contains ELENA compiler class implementation.
//
//                                             (C)2021-2026, by Aleksey Rakov
//---------------------------------------------------------------------------

//#define FULL_OUTOUT_INFO 1

#include "compiler.h"
#include "langcommon.h"
#include <errno.h>
#include <utility>

#include "bytecode.h"

using namespace elena_lang;

typedef ExpressionAttribute   EAttr;
typedef ExpressionAttributes  EAttrs;
typedef TypeResolveMode       TAttr;

DISABLE_WARNING_PUSH
DISABLE_WARNING_EXPENSIVE_COPY

// --- helper routines ---

static inline EAttr operator | (const EAttr& l, const EAttr& r)
{
   return (EAttr)((pos64_t)l | (pos64_t)r);
}

static inline EAttr operator & (const EAttr& l, const EAttr& r)
{
   return (EAttr)((pos64_t)l & (pos64_t)r);
}

static inline MethodHint operator & (const ref_t& l, const MethodHint& r)
{
   return (MethodHint)(l & (unsigned int)r);
}

static inline MethodHint operator | (const ref_t& l, const MethodHint& r)
{
   return (MethodHint)(l | (unsigned int)r);
}

static inline TAttr operator | (const TAttr& l, const TAttr& r)
{
   return (TAttr)((pos_t)l | (pos_t)r);
}

static inline TAttr operator & (const TAttr& l, const TAttr& r)
{
   return (TAttr)((pos_t)l & (pos_t)r);
}

static inline CompatibleMode operator | (const CompatibleMode& l, const CompatibleMode& r)
{
   return (CompatibleMode)((int)l | (int)r);
}

static inline bool isUnboxingRequired(TargetMode mode)
{
   return mode == TargetMode::UnboxingRequired || mode == TargetMode::RefUnboxingRequired
      || mode == TargetMode::LocalUnboxingRequired || mode == TargetMode::LocalAddressUnboxingRequired
      || mode == TargetMode::ConditionalUnboxingRequired;
}

//inline void testNodes(SyntaxNode node)
//{
//   SyntaxNode current = node.firstChild();
//   while (current != SyntaxKey::None) {
//      testNodes(current);
//
//      current = current.nextNode();
//   }
//}

//inline void testNodes(BuildNode node)
//{
//   BuildNode current = node.firstChild();
//   while (current != BuildKey::None) {
//      testNodes(current);
//
//      current = current.nextNode();
//   }
//}

static inline bool isSimpleNode(SyntaxNode node)
{
   SyntaxNode current = node.firstChild();

   if (current == SyntaxKey::Expression && current.nextNode() == SyntaxKey::None) {
      return isSimpleNode(current);
   }
   else if (current == SyntaxKey::Object && current.nextNode() == SyntaxKey::None) {
      return true;
   }
   return false;
}

static inline bool isSelfCall(ObjectInfo target)
{
   switch (target.kind) {
      case ObjectKind::SelfLocal:
      case ObjectKind::SelfBoxableLocal:
      case ObjectKind::OuterSelf:
      case ObjectKind::ClassSelf:
      case ObjectKind::ConstructorSelf:
         //case okInternalSelf:
         return true;
      default:
         return false;
   }
}

static inline ref_t getSignature(ModuleBase* module, mssg_t message)
{
   pos_t argCount = 0;
   ref_t actionRef = 0, flags = 0, signRef = 0;
   decodeMessage(message, actionRef, argCount, flags);

   if (argCount <= (test(flags, FUNCTION_MESSAGE) ? 0u : 1u))
      return 0;

   module->resolveAction(actionRef, signRef);

   return signRef;
}

static inline void addOutRetVal(ArgumentsInfo& arguments, ObjectInfo& tempRetVal)
{
   if (tempRetVal.kind == ObjectKind::TempLocal) {
      arguments.add({ ObjectKind::RefLocal, { V_OUTWRAPPER, tempRetVal.typeInfo.typeRef }, tempRetVal.argument, tempRetVal.extra });
   }
   else arguments.add({ ObjectKind::TempLocalAddress, { V_OUTWRAPPER, tempRetVal.typeInfo.typeRef }, tempRetVal.argument, tempRetVal.extra });
}

static inline bool validateGenericClosure(ref_t* signature, size_t length)
{
   for (size_t i = 1; i < length; i++) {
      if (signature[i - 1] != signature[i])
         return false;
   }

   return true;
}

static inline ref_t mapAsWeakReference(ModuleScopeBase* scope, ref_t reference)
{
   ustr_t refName = scope->module->resolveReference(reference);

#ifndef  NDEBUG
   // make sure that only real template based classes are mapped
   assert(refName.find('#') != NOTFOUND_POS);
#endif //  _DEBUG

   if (!isWeakReference(refName)) {
      size_t index = refName.findLast('\'', 0);

      refName = refName + index;
   }

   if (!isTemplateWeakReference(refName)) {
      IdentifierString weakName(TEMPLATE_PREFIX_NS, refName + 1);

      reference = scope->module->mapReference(*weakName);
   }

   return reference;
}

static inline void copyVerifications(Compiler::VerifiedMap& dest, Compiler::VerifiedMap& sour)
{
   for (auto it = sour.start(); !it.eof(); ++it) {
      dest.add(*it);
   }
}

static inline void declareTemplateParameters(ModuleBase* module, TemplateTypeList& typeList,
   SyntaxTree& dummyTree, List<SyntaxNode>& parameters)
{
   SyntaxTreeWriter dummyWriter(dummyTree);
   dummyWriter.newNode(SyntaxKey::Root);

   for (size_t i = 0; i < typeList.count(); i++) {
      TypeInfo elementInfo = typeList[i];

      assert(!isPrimitiveRef(elementInfo.typeRef)); // NOTE that the code must check if it is nullable

      dummyWriter.newNode(SyntaxKey::TemplateArg, elementInfo.typeRef);

      parameters.add(dummyWriter.CurrentNode());

      dummyWriter.newNode(elementInfo.nillable ? SyntaxKey::NullableType : SyntaxKey::Type);

      ustr_t referenceName = module->resolveReference(elementInfo.typeRef);
      if (isWeakReference(referenceName)) {
         dummyWriter.appendNode(SyntaxKey::reference, referenceName);
      }
      else dummyWriter.appendNode(SyntaxKey::globalreference, referenceName);

      dummyWriter.closeNode();
      dummyWriter.closeNode();
   }

   dummyWriter.closeNode();
}

static inline void declareArguments(SyntaxNode node, SyntaxTree& dummyTree, List<SyntaxNode>& arguments)
{
   SyntaxTreeWriter dummyWriter(dummyTree);
   dummyWriter.newNode(SyntaxKey::Root);

   SyntaxNode current = node.firstChild();
   while (current != SyntaxKey::None) {
      switch (current.key) {
         case SyntaxKey::Expression:
            dummyWriter.newNode(SyntaxKey::Expression);

            arguments.add(dummyWriter.CurrentNode());
            SyntaxTree::copyNode(dummyWriter, current);

            dummyWriter.closeNode();
            break;
         default:
            break;
      }

      current = current.nextNode();
   }

   dummyWriter.closeNode();
}

static inline ref_t mapIntConstant(ModuleScopeBase* moduleScope, int integer)
{
   String<char, 20> s;

   // convert back to string as a decimal integer
   s.appendInt(integer, 16);

   return moduleScope->module->mapConstant(s.str());
}

static inline bool isConstant(ObjectKind kind)
{
   switch (kind) {
      case ObjectKind::IntLiteral:
      case ObjectKind::Float64Literal:
      case ObjectKind::Float32Literal:
      case ObjectKind::LongLiteral:
      case ObjectKind::StringLiteral:
      case ObjectKind::WideStringLiteral:
      case ObjectKind::Singleton:
         return true;
      default:
         return false;
   }
}

static inline bool isSingleObject(ObjectKind kind)
{
   switch (kind)
   {
      case ObjectKind::CharacterLiteral:
      case ObjectKind::ConstantLiteral:
      case ObjectKind::MssgNameLiteral:
      case ObjectKind::PropertyNameLiteral:
      case ObjectKind::MssgLiteral:
      case ObjectKind::ExtMssgLiteral:
      case ObjectKind::Nil:
      case ObjectKind::Class:
      case ObjectKind::ClassSelf:
      case ObjectKind::ConstructorSelf:
      case ObjectKind::Param:
      case ObjectKind::ParamReference:
      case ObjectKind::ParamAddress:
      case ObjectKind::ByRefParam:
      case ObjectKind::ByRefParamAddress:
      case ObjectKind::OutParam:
      case ObjectKind::OutParamAddress:
      case ObjectKind::Local:
      case ObjectKind::LocalReference:
      case ObjectKind::RefLocal:
      case ObjectKind::TempLocal:
      case ObjectKind::SelfLocal:
      case ObjectKind::SuperLocal:
      case ObjectKind::ReadOnlySelfLocal:
      case ObjectKind::LocalAddress:
      case ObjectKind::TempLocalAddress:
      case ObjectKind::ReadOnlyFieldAddress:
      case ObjectKind::FieldAddress:
      case ObjectKind::ReadOnlyField:
      case ObjectKind::Field:
      case ObjectKind::Outer:
      case ObjectKind::OuterField:
      case ObjectKind::OuterSelf:
      case ObjectKind::Closure:
      case ObjectKind::ClassConstant:
      case ObjectKind::Constant:
      case ObjectKind::ConstArray:
      case ObjectKind::StaticField:
      case ObjectKind::StaticThreadField:
      case ObjectKind::StaticConstField:
      case ObjectKind::ClassStaticConstField:
      case ObjectKind::LocalField:
         return true;
      default:
         return isConstant(kind);
   }
}

static inline bool isReadOnlyOperand(ObjectKind kind)
{
   switch (kind) {
      case ObjectKind::ReadOnlySelfLocal:
      case ObjectKind::ReadOnlyField:
      case ObjectKind::ReadOnlyFieldAddress:
         return true;
      default:
         return false;
   }
}

static inline bool areConstants(ArgumentsInfo& args)
{
   for (size_t i = 0; i < args.count(); i++) {
      if (!isConstant(args[i].kind))
         return false;
   }

   return true;
}

static inline ref_t mapLongConstant(Compiler::Scope& scope, long long integer)
{
   String<char, 40> s;

   // convert back to string as a decimal integer
   s.appendLong(integer, 16);

   return scope.moduleScope->module->mapConstant(s.str());
}

static inline ref_t mapUIntConstant(Compiler::Scope& scope, int integer)
{
   String<char, 20> s;

   // convert back to string as a decimal integer
   s.appendUInt(integer, 16);

   return scope.moduleScope->module->mapConstant(s.str());
}

static inline ref_t mapFloat64Const(ModuleBase* module, double val)
{
   String<char, 30> s;

   // convert back to string as a decimal integer
   s.appendDouble(val);

   return module->mapConstant(s.str());
}

static inline ref_t mapFloat32Const(ModuleBase* module, float val)
{
   String<char, 30> s;

   // convert back to string as a decimal integer
   s.appendFloat(val);

   return module->mapConstant(s.str());
}

static inline ref_t getArgumentSignature(ModuleBase* module, ref_t signatureRef)
{
   ref_t signatures[ARG_COUNT];
   size_t len = module->resolveSignature(signatureRef, signatures);

   return module->mapSignature(signatures + 1, len - 1, false);
}

static bool inline isExtensionDeclaration(SyntaxNode node)
{
   if (SyntaxTree::ifChildExists(node, SyntaxKey::Attribute, V_EXTENSION))
      return true;

   return false;
}

static inline bool isWithSpreadOperation(SyntaxNode current)
{
   return SyntaxTree::gotoNode(current, SyntaxKey::SpreadOperation) == SyntaxKey::SpreadOperation;
}

// --- Interpreter ---

Interpreter::Interpreter(ModuleScopeBase* scope, CompilerLogic* logic)
{
   _scope = scope;
   _logic = logic;
}

ObjectInfo Interpreter::mapStringConstant(ustr_t s)
{
   return ObjectInfo(ObjectKind::StringLiteral, { V_STRING }, _scope->module->mapConstant(s));
}

ObjectInfo Interpreter::mapWideStringConstant(ustr_t s)
{
   return ObjectInfo(ObjectKind::WideStringLiteral, { V_WIDESTRING }, _scope->module->mapConstant(s));
}

void Interpreter::addTypeListItem(ref_t dictionaryRef, ref_t symbolRef, ref_t mask)
{
   MemoryBase* dictionary = _scope->module->mapSection(dictionaryRef | mskTypeListRef, true);
   if (!dictionary)
      throw InternalError(errFatalError);

   _logic->writeArrayEntry(dictionary, symbolRef | mask);
}

void Interpreter::addConstArrayItem(ref_t dictionaryRef, ref_t item, ref_t mask)
{
   MemoryBase* dictionary = _scope->module->mapSection(dictionaryRef | mskConstArray, true);
   if (!dictionary)
      throw InternalError(errFatalError);

   _logic->writeArrayReference(dictionary, item | mask);
}

void Interpreter::addIntArrayItem(ref_t dictionaryRef, int value)
{
   MemoryBase* dictionary = _scope->module->mapSection(dictionaryRef | mskConstant, true);
   if (!dictionary)
      throw InternalError(errFatalError);

   MemoryWriter writer(dictionary);
   writer.writeDWord(value);
}

void Interpreter :: addByteArrayItem(ref_t dictionaryRef, int value)
{
   MemoryBase* dictionary = _scope->module->mapSection(dictionaryRef | mskConstant, true);
   if (!dictionary)
      throw InternalError(errFatalError);

   MemoryWriter writer(dictionary);
   writer.writeByte(value);
}

void Interpreter::addWordArrayItem(ref_t dictionaryRef, int value)
{
   MemoryBase* dictionary = _scope->module->mapSection(dictionaryRef | mskConstant, true);
   if (!dictionary)
      throw InternalError(errFatalError);

   MemoryWriter writer(dictionary);
   writer.writeWord(value);
}

void Interpreter::addLongArrayItem(ref_t dictionaryRef, long long value)
{
   MemoryBase* dictionary = _scope->module->mapSection(dictionaryRef | mskConstant, true);
   if (!dictionary)
      throw InternalError(errFatalError);

   MemoryWriter writer(dictionary);
   writer.writeQWord(value);
}

void Interpreter::addFloat64ArrayItem(ref_t dictionaryRef, double value)
{
   MemoryBase* dictionary = _scope->module->mapSection(dictionaryRef | mskConstant, true);
   if (!dictionary)
      throw InternalError(errFatalError);

   MemoryWriter writer(dictionary);
   writer.write(&value, sizeof(value));
}

void Interpreter :: addFloat32ArrayItem(ref_t dictionaryRef, float value)
{
   MemoryBase* dictionary = _scope->module->mapSection(dictionaryRef | mskConstant, true);
   if (!dictionary)
      throw InternalError(errFatalError);

   MemoryWriter writer(dictionary);
   writer.write(&value, sizeof(value));
}

void Interpreter::addMssgNameArrayItem(ref_t dictionaryRef, ref_t constRef)
{
   MemoryBase* dictionary = _scope->module->mapSection(dictionaryRef | mskConstant, true);
   if (!dictionary)
      throw InternalError(errFatalError);

   MemoryWriter writer(dictionary);
   writer.writeDReference(constRef | mskMssgNameLiteralRef, /*constRef | mskMssgNameLiteralRef*/0);
}

void Interpreter::setTypeMapValue(ref_t dictionaryRef, ustr_t key, ref_t reference)
{
   MemoryBase* dictionary = _scope->module->mapSection(dictionaryRef | mskTypeMapRef, true);
   if (!dictionary)
      throw InternalError(errFatalError);

   _logic->writeTypeMapEntry(dictionary, key, reference);
}

void Interpreter::setAttributeMapValue(ref_t dictionaryRef, ustr_t key, int value)
{
   MemoryBase* dictionary = _scope->module->mapSection(dictionaryRef | mskAttributeMapRef, true);
   if (!dictionary)
      throw InternalError(errFatalError);

   _logic->writeAttributeMapEntry(dictionary, key, value);
}

void Interpreter::setAttributeMapValue(ref_t dictionaryRef, ustr_t key, ustr_t value)
{
   MemoryBase* dictionary = _scope->module->mapSection(dictionaryRef | mskStringMapRef, true);
   if (!dictionary)
      throw InternalError(errFatalError);

   _logic->writeAttributeMapEntry(dictionary, key, value);
}

bool Interpreter::evalDictionaryOp(ref_t operator_id, ArgumentsInfo& args)
{
   ObjectInfo loperand = args[0];
   ObjectInfo roperand = args[1];

   if (args.count() == 3) {
      if (loperand.kind == ObjectKind::AttributeDictionary && roperand.kind == ObjectKind::IntLiteral
         && args[2].kind == ObjectKind::StringLiteral)
      {
         ObjectInfo ioperand = args[2];

         ustr_t key = _scope->module->resolveConstant(ioperand.reference);
         int value = roperand.extra;

         if (operator_id == SET_INDEXER_OPERATOR_ID) {
            setAttributeMapValue(loperand.reference, key, value);

            return true;
         }
      }
      else if (loperand.kind == ObjectKind::TypeDictionary
         && (roperand.kind == ObjectKind::Symbol || roperand.kind == ObjectKind::Template || roperand.kind == ObjectKind::Class)
         && args[2].kind == ObjectKind::StringLiteral)
      {
         ObjectInfo ioperand = args[2];

         ustr_t key = _scope->module->resolveConstant(ioperand.reference);
         ref_t reference = roperand.reference;

         if (operator_id == SET_INDEXER_OPERATOR_ID) {
            setTypeMapValue(loperand.reference, key, reference);

            return true;
         }
      }
      else if (loperand.kind == ObjectKind::StringDictionary
         && (roperand.kind == ObjectKind::StringLiteral)
         && args[2].kind == ObjectKind::StringLiteral)
      {
         ObjectInfo ioperand = args[2];

         ustr_t key = _scope->module->resolveConstant(ioperand.reference);
         ustr_t value = _scope->module->resolveConstant(roperand.reference);

         if (operator_id == SET_INDEXER_OPERATOR_ID) {
            setAttributeMapValue(loperand.reference, key, value);

            return true;
         }
      }
   }

   return false;
}

void Interpreter::copyConstCollection(ref_t sourRef, ref_t destRef, bool byValue)
{
   ref_t mask = byValue ? mskConstant : mskConstArray;

   auto sourceInfo = _scope->getSection(_scope->module->resolveReference(sourRef), mask, true);
   MemoryBase* target = _scope->module->mapSection(destRef | mask, false);

   MemoryReader reader(sourceInfo.section);
   MemoryWriter writer(target);

   writer.copyFrom(&reader, sourceInfo.section->length());

   for (auto it = RelocationMap::Iterator(sourceInfo.section->getReferences()); !it.eof(); ++it) {
      ref_t currentMask = it.key() & mskAnyRef;
      ref_t currentRef = it.key() & ~mskAnyRef;

      if (currentMask == mskMssgNameLiteralRef || currentMask == mskPropNameLiteralRef) {
         target->addReference(ImportHelper::importAction(sourceInfo.module, currentRef, _scope->module) | currentMask, *it);
      }
      else target->addReference(ImportHelper::importReference(sourceInfo.module, currentRef, _scope->module) | currentMask, *it);
   }
}

ObjectInfo Interpreter :: createConstCollection(ref_t arrayRef, ref_t typeRef, ArgumentsInfo& args, bool byValue, int elementSize)
{
   ref_t mask = byValue ? mskConstant : mskConstArray;
   auto section = _scope->module->mapSection(arrayRef | mask, false);

   for (size_t i = 0; i < args.count(); i++) {
      ObjectInfo arg = args[i];
      switch (arg.kind) {
         case ObjectKind::StringLiteral:
            addConstArrayItem(arrayRef, arg.reference, mskLiteralRef);
            break;
         case ObjectKind::IntLiteral:
            if (byValue) {
               int size = elementSize;
               if (!elementSize)
                  size = _logic->defineStructSize(*_scope, arg.typeInfo.typeRef).size;

               switch (size) {
                  case 1:
                     addByteArrayItem(arrayRef, arg.extra);
                     break;
                  case 2:
                     addWordArrayItem(arrayRef, arg.extra);
                     break;
                  case 8:
                     addLongArrayItem(arrayRef, arg.extra);
                     break;
                  case 4:
                  default:
                     addIntArrayItem(arrayRef, arg.extra);
                     break;
               }               
            }
            else addConstArrayItem(arrayRef, arg.reference, mskIntLiteralRef);
            break;
         case ObjectKind::LongLiteral:
            if (byValue) {
               ustr_t valStr = _scope->module->resolveConstant(arg.reference);
               long long val = StrConvertor::toLong(valStr, 16);

               addLongArrayItem(arrayRef, val);
            }
            else addConstArrayItem(arrayRef, arg.reference, mskLongLiteralRef);
            break;
         case ObjectKind::Float64Literal:
            if (byValue) {
               ustr_t valStr = _scope->module->resolveConstant(arg.reference);
               double val = StrConvertor::toDouble(valStr);

               addFloat64ArrayItem(arrayRef, val);
            }
            else addConstArrayItem(arrayRef, arg.reference, mskRealLiteralRef);
            break;
         case ObjectKind::Float32Literal:
            if (byValue) {
               ustr_t valStr = _scope->module->resolveConstant(arg.reference);
               float val = StrConvertor::toFloat(valStr);

               addFloat32ArrayItem(arrayRef, val);
            }
            else addConstArrayItem(arrayRef, arg.reference, mskFloatLiteralRef);
            break;
         case ObjectKind::Singleton:
         case ObjectKind::Class:
            addConstArrayItem(arrayRef, arg.reference, mskVMTRef);
            break;
         case ObjectKind::MssgNameLiteral:
            addMssgNameArrayItem(arrayRef, arg.reference);
            break;
         default:
            assert(false);
            break;
      }
   }

   if (typeRef)
      section->addReference(typeRef | mskVMTRef, (pos_t)-4);

   return { byValue ? ObjectKind::Constant : ObjectKind::ConstArray,
      { typeRef }, arrayRef };
}

bool Interpreter::evalObjArrayOp(ref_t/* operator_id*/, ArgumentsInfo& args)
{
   ObjectInfo loperand = args[0];
   ObjectInfo roperand = args[1];
   if (loperand.kind == ObjectKind::TypeList) {
      ref_t mask = 0;
      switch (roperand.kind) {
         case ObjectKind::Symbol:
            mask = mskSymbolRef;
            break;
         case ObjectKind::Singleton:
         case ObjectKind::Class:
            mask = mskVMTRef;
            break;
         default:
            break;
      }
      if (mask != 0) {
         addTypeListItem(loperand.reference, roperand.reference, mask);

         return true;
      }
   }

   return false;
}

bool Interpreter::evalIntOp(ref_t operator_id, ArgumentsInfo& args, ObjectInfo& retVal)
{
   ObjectInfo loperand = args[0];
   ObjectInfo roperand = args[1];

   switch (operator_id) {
      case ADD_OPERATOR_ID:
         if (loperand.kind == ObjectKind::IntLiteral && roperand.kind == ObjectKind::IntLiteral) {
            int value = loperand.extra + roperand.extra;

            retVal = { ObjectKind::IntLiteral, { V_INT32 }, ::mapIntConstant(_scope, value), value };

            return true;
         }
         break;
      case SUB_OPERATOR_ID:
         if (loperand.kind == ObjectKind::IntLiteral && roperand.kind == ObjectKind::IntLiteral) {
            int value = loperand.extra - roperand.extra;

            retVal = { ObjectKind::IntLiteral, { V_INT32 }, ::mapIntConstant(_scope, value), value };

            return true;
         }
         break;
      case MUL_OPERATOR_ID:
         if (loperand.kind == ObjectKind::IntLiteral && roperand.kind == ObjectKind::IntLiteral) {
            int value = loperand.extra * roperand.extra;

            retVal = { ObjectKind::IntLiteral, { V_INT32 }, ::mapIntConstant(_scope, value), value };

            return true;
         }
         break;
      case DIV_OPERATOR_ID:
         if (loperand.kind == ObjectKind::IntLiteral && roperand.kind == ObjectKind::IntLiteral) {
            int value = loperand.extra / roperand.extra;

            retVal = { ObjectKind::IntLiteral, { V_INT32 }, ::mapIntConstant(_scope, value), value };

            return true;
         }
         break;
      case BAND_OPERATOR_ID:
         if (loperand.kind == ObjectKind::IntLiteral && roperand.kind == ObjectKind::IntLiteral) {
            int value = loperand.extra & roperand.extra;

            retVal = { ObjectKind::IntLiteral, { V_INT32 }, ::mapIntConstant(_scope, value), value };

            return true;
         }
         break;
      case BOR_OPERATOR_ID:
         if (loperand.kind == ObjectKind::IntLiteral && roperand.kind == ObjectKind::IntLiteral) {
            int value = loperand.extra | roperand.extra;

            retVal = { ObjectKind::IntLiteral, { V_INT32 }, ::mapIntConstant(_scope, value), value };

            return true;
         }
         break;
      case BXOR_OPERATOR_ID:
         if (loperand.kind == ObjectKind::IntLiteral && roperand.kind == ObjectKind::IntLiteral) {
            int value = loperand.extra ^ roperand.extra;

            retVal = { ObjectKind::IntLiteral, { V_INT32 }, ::mapIntConstant(_scope, value), value };

            return true;
         }
         break;
      case SHL_OPERATOR_ID:
         if (loperand.kind == ObjectKind::IntLiteral && roperand.kind == ObjectKind::IntLiteral) {
            int value = loperand.extra << roperand.extra;

            retVal = { ObjectKind::IntLiteral, { V_INT32 }, ::mapIntConstant(_scope, value), value };

            return true;
         }
         break;
      case SHR_OPERATOR_ID:
         if (loperand.kind == ObjectKind::IntLiteral && roperand.kind == ObjectKind::IntLiteral) {
            int value = loperand.extra >> roperand.extra;

            retVal = { ObjectKind::IntLiteral, { V_INT32 }, ::mapIntConstant(_scope, value), value };

            return true;
         }
         break;
      default:
         break;
   }
   return false;
}

bool Interpreter :: evalClassPropCondOp(ref_t operator_id, ArgumentsInfo& args, ObjectInfo& retVal)
{
   ObjectInfo loperand = args[0];
   ObjectInfo roperand = args[1];

   bool inverted = false;
   switch (operator_id) {
      case NOTEQUAL_OPERATOR_ID:
         inverted = true;
      case EQUAL_OPERATOR_ID:
         if (loperand.kind == ObjectKind::ClassPropertyInfo && roperand.kind == ObjectKind::IntLiteral) {
            bool value = test(loperand.extra, roperand.extra);
            if (inverted)
               value = !inverted;

            retVal = { ObjectKind::Singleton, { V_FLAG }, 0, value ? -1 : 0 };

            return true;
         }
         break;
  
      default:
         assert(false);
         break;
   }

   return false;
}

bool Interpreter :: defineClassMetaProperty(ref_t classRef, ref_t& propValue)
{
   propValue = 0;
   ClassInfo classInfo;
   if (!_logic->defineClassInfo(*_scope, classInfo, classRef, true, true))
      return false;

   if (test(classInfo.header.flags, elClassClass)) {
      propValue |= metaClassPropIsClassClass;
   }
   else propValue |= metaClassPropIsClass;

   if (test(classInfo.header.flags, elReadOnlyRole)) {
      propValue |= metaClassPropIsReadonly;
   }
   if (test(classInfo.header.flags, elStateless)) {
      propValue |= metaClassPropIsSingleton;
   }
   else if (test(classInfo.header.flags, elStructure)) {
      propValue |= metaClassPropIsStruct;
   }

   switch (classInfo.header.flags & elDebugMask) {
      case elInterface:
      case elWeakInterface:
         propValue |= metaClassPropIsInterface;
         break;
   }

   if (test(classInfo.header.flags, elClosed) && classInfo.header.parentRef) {
      ref_t parentPropValue = 0;
      if (defineClassMetaProperty(classInfo.header.parentRef, parentPropValue)) {
         if (!test(propValue, metaClassPropIsInterface) && 
            (test(parentPropValue, metaClassPropIsInterface) || test(parentPropValue, metaClassPropIsInterfaceBased)))
         {
            propValue |= metaClassPropIsInterfaceBased;
         }
      }
   }

   return true;
}

bool Interpreter :: evalMetaPropOp(ref_t, ArgumentsInfo& args, ObjectInfo& retVal)
{
   ObjectInfo loperand = args[0];

   ref_t classRef = 0;
   ref_t extraInfo = 0;
   if (loperand.kind == ObjectKind::Symbol) {
      classRef = loperand.reference;
   }

   if (classRef && !defineClassMetaProperty(classRef, extraInfo)) {
      classRef = 0;
   }

   if (classRef) {
      retVal = { ObjectKind::ClassPropertyInfo, V_CLASSPROPERTY, classRef, extraInfo };

      return true;
   }

   return false;
}

bool Interpreter :: evalIntCondOp(ref_t operator_id, ArgumentsInfo& args, ObjectInfo& retVal)
{
   ObjectInfo loperand = args[0];
   ObjectInfo roperand = args[1];

   switch (operator_id) {
      case EQUAL_OPERATOR_ID:
         if (loperand.kind == ObjectKind::IntLiteral && roperand.kind == ObjectKind::IntLiteral) {
            bool value = loperand.extra == roperand.extra;

            retVal = { ObjectKind::Singleton, { V_FLAG }, 0, value ? -1 : 0 };

            return true;
         }
         break;
      case NOTEQUAL_OPERATOR_ID:
         if (loperand.kind == ObjectKind::IntLiteral && roperand.kind == ObjectKind::IntLiteral) {
            bool value = loperand.extra != roperand.extra;

            retVal = { ObjectKind::Singleton, { V_FLAG }, 0, value ? -1 : 0 };

            return true;
         }
         break;
      case GREATER_OPERATOR_ID:
         if (loperand.kind == ObjectKind::IntLiteral && roperand.kind == ObjectKind::IntLiteral) {
            bool value = loperand.extra > roperand.extra;

            retVal = { ObjectKind::Singleton, { V_FLAG }, 0, value ? -1 : 0 };

            return true;
         }
         break;
      case NOTGREATER_OPERATOR_ID:
         if (loperand.kind == ObjectKind::IntLiteral && roperand.kind == ObjectKind::IntLiteral) {
            bool value = loperand.extra <= roperand.extra;

            retVal = { ObjectKind::Singleton, { V_FLAG }, 0, value ? -1 : 0 };

            return true;
         }
         break;
      case LESS_OPERATOR_ID:
         if (loperand.kind == ObjectKind::IntLiteral && roperand.kind == ObjectKind::IntLiteral) {
            bool value = loperand.extra < roperand.extra;

            retVal = { ObjectKind::Singleton, { V_FLAG }, 0, value ? -1 : 0 };

            return true;
         }
         break;
      case NOTLESS_OPERATOR_ID:
         if (loperand.kind == ObjectKind::IntLiteral && roperand.kind == ObjectKind::IntLiteral) {
            bool value = loperand.extra >= roperand.extra;

            retVal = { ObjectKind::Singleton, { V_FLAG }, 0, value ? -1 : 0 };

            return true;
         }
         break;
      default:
         break;
   }
   return false;
}

bool Interpreter::evalRealOp(ref_t operator_id, ArgumentsInfo& args, ObjectInfo& retVal)
{
   ObjectInfo loperand = args[0];
   ObjectInfo roperand = args[1];

   double lvalue = 0;
   double rvalue = 0;

   if (loperand.kind == ObjectKind::Float64Literal && roperand.kind == ObjectKind::Float64Literal) {
      ustr_t valueStr = _scope->module->resolveConstant(loperand.reference);
      lvalue = StrConvertor::toDouble(valueStr);

      valueStr = _scope->module->resolveConstant(roperand.reference);
      rvalue = StrConvertor::toDouble(valueStr);
   }
   else return false;

   double result = 0;
   switch (operator_id) {
      case ADD_OPERATOR_ID:
         result = lvalue + rvalue;
         break;
      case SUB_OPERATOR_ID:
         result = lvalue - rvalue;
         break;
      case MUL_OPERATOR_ID:
         result = lvalue * rvalue;
         break;
      case DIV_OPERATOR_ID:
         result = lvalue / rvalue;
         break;
      default:
         return false;
   }

   retVal = { ObjectKind::Float64Literal, { V_FLOAT64 }, ::mapFloat64Const(_scope->module, result) };

   return true;
}

static inline bool evalFlag(ObjectInfo& info)
{
   return info.extra == -1;
}

bool Interpreter :: evalBoolOp(ref_t operator_id, ArgumentsInfo& args, ObjectInfo& retVal)
{
   ObjectInfo loperand = args[0];
   ObjectInfo roperand = args[1];

   if (loperand.typeInfo.typeRef != V_FLAG || roperand.typeInfo.typeRef != V_FLAG)
      return false;

   bool result = false;
   switch (operator_id) {
      case AND_OPERATOR_ID:
         result = evalFlag(loperand) && evalFlag(roperand);
         break;
      case OR_OPERATOR_ID:
         result = evalFlag(loperand) || evalFlag(roperand);
         break;
      default:
         return false;
   }

   retVal = { ObjectKind::Object, { V_FLAG }, 0, result ? -1 : 0 };

   return true;
}

bool Interpreter :: evalProjectInfoOp(ref_t/* operator_id*/, ArgumentsInfo& args, ObjectInfo& retVal)
{
   ObjectInfo loperand = args[0];
   ObjectInfo roperand = args[1];

   if (loperand.kind == ObjectKind::ProjectInfo && roperand.kind == ObjectKind::StringLiteral) {
      ustr_t variableName = _scope->module->resolveConstant(roperand.reference);
   
      retVal = { ObjectKind::ProjectVariable, { V_FLAG }, 0, _scope->checkMetaVariable(variableName) ? -1 : 0 };

      return true;
   }
   else if (loperand.kind == ObjectKind::ProjectConstants && roperand.kind == ObjectKind::StringLiteral) {
      ustr_t variableName = _scope->module->resolveConstant(roperand.reference);
      ustr_t value = _scope->getMetaConstant(variableName);

      if (!value.empty()) {
         retVal = mapStringConstant(value);

         return true;
      }
   }
   return false;
}

bool Interpreter::evalDeclOp(ref_t operator_id, ArgumentsInfo& args, ObjectInfo& retVal)
{
   ObjectInfo loperand = args[0];
   if (operator_id == NAME_OPERATOR_ID) {
      switch (loperand.kind) {
         case ObjectKind::Template:
         {
            ReferenceProperName name(_scope->resolveFullName(loperand.reference));

            retVal = mapStringConstant(*name);

            return true;
         }
         case ObjectKind::Class:
         case ObjectKind::ClassSelf:
            retVal = { ObjectKind::SelfName };
            return true;
         case ObjectKind::Symbol:
            retVal = { ObjectKind::SymbolName };
            return true;
         case ObjectKind::Method:
            retVal = { ObjectKind::MethodName };
            return true;
         case ObjectKind::Field:
            retVal = { ObjectKind::FieldName, { V_STRING }, loperand.reference };
            return true;
         case ObjectKind::ConstGetter:
            retVal = { ObjectKind::StringLiteral, { V_STRING }, loperand.extra };
            return true;
         default:
            break;
      }
   }
   else if (operator_id == REFERENCE_OPERATOR_ID && loperand.kind == ObjectKind::Class) {
      retVal = { ObjectKind::SelfPackage };

      return true;
   }

   return false;
}

bool Interpreter::eval(BuildKey key, ref_t operator_id, ArgumentsInfo& arguments, ObjectInfo& retVal)
{
   switch (key) {
      case BuildKey::DictionaryOp:
         return evalDictionaryOp(operator_id, arguments);
      case BuildKey::ObjArrayOp:
         return evalObjArrayOp(operator_id, arguments);
         //case BuildKey::DeclDictionaryOp:
         //   return evalDeclDictionaryOp(operator_id, arguments);
      case BuildKey::DeclOp:
         return evalDeclOp(operator_id, arguments, retVal);
      case BuildKey::IntOp:
         return evalIntOp(operator_id, arguments, retVal);
      case BuildKey::RealOp:
         return evalRealOp(operator_id, arguments, retVal);
      case BuildKey::ProjectInfoOp:
         return evalProjectInfoOp(operator_id, arguments, retVal);
      case BuildKey::ProjectConstsOp:
         return evalProjectInfoOp(operator_id, arguments, retVal);
      case BuildKey::IntCondOp:
         return evalIntCondOp(operator_id, arguments, retVal);
      case BuildKey::MetaPropOp:
         return evalMetaPropOp(operator_id, arguments, retVal);
      case BuildKey::ClassPropCondOp:
         return evalClassPropCondOp(operator_id, arguments, retVal);
      default:
         return false;
   }
}

// --- Compiler::NamespaceScope ---

Compiler::NamespaceScope::NamespaceScope(NamespaceScope* parent) :
   Scope(parent),
   shortcuts({}),
   forwards(0),
   importedNs(nullptr),
   extensions({}),
   extensionTemplates(nullptr),
   extensionTargets(INVALID_REF),
   extensionDispatchers(INVALID_REF),
   declaredExtensions({}),
   intConstants(0)
{
   nsName.copy(*parent->nsName);
   sourcePath.copy(*parent->sourcePath);
   defaultVisibility = parent->defaultVisibility;
   errorProcessor = parent->errorProcessor;
   outerExtensionList = parent->outerExtensionList;
}

void Compiler::NamespaceScope::addExtension(mssg_t message, ref_t extRef, mssg_t strongMessage)
{
   extensions.add(message, { extRef, strongMessage });
}

ref_t Compiler::NamespaceScope::resolveExtensionTarget(ref_t reference)
{
   ref_t resolved = extensionTargets.get(reference);
   if (resolved == INVALID_REF) {
      ClassInfo classInfo;
      moduleScope->loadClassInfo(classInfo, reference);

      resolved = classInfo.attributes.get({ 0, ClassAttribute::ExtensionRef });
      extensionTargets.add(reference, resolved);
   }

   return resolved;
}

void Compiler::NamespaceScope::raiseError(int message, SyntaxNode terminal)
{
   errorProcessor->raiseTerminalError(message, *sourcePath, terminal);
}

void Compiler::NamespaceScope::raiseError(int message, SyntaxNode terminal, ustr_t arg)
{
   errorProcessor->raiseTerminalError(message, *sourcePath, terminal, arg);
}

void Compiler::NamespaceScope::raiseWarning(int level, int message, SyntaxNode terminal)
{
   errorProcessor->raiseTerminalWarning(level, message, *sourcePath, terminal);
}

void Compiler::NamespaceScope::raiseWarning(int level, int message, SyntaxNode terminal, ustr_t arg)
{
   errorProcessor->raiseTerminalWarning(level, message, *sourcePath, terminal, arg);
}

ObjectInfo Compiler::NamespaceScope::defineConstant(SymbolInfo info)
{
   if (info.typeRef == moduleScope->buildins.intReference) {
      int value = 0;
      if (!intConstants.exist(info.valueRef)) {
         auto sectionInfo = moduleScope->getSection(module->resolveReference(info.valueRef), mskConstant, true);
         assert(sectionInfo.section != nullptr);

         MemoryReader reader(sectionInfo.section);

         value = reader.getDWord();

         defineIntConstant(info.valueRef, value);
      }
      else value = intConstants.get(info.valueRef);

      return { ObjectKind::IntLiteral, { V_INT32 }, ::mapIntConstant(moduleScope, value), value };
   }
   else if (info.symbolType == SymbolType::ConstantArray) {
      return { ObjectKind::ConstArray, { info.typeRef }, info.valueRef, info.valueRef };
   }
   return { ObjectKind::Constant, { info.typeRef }, info.valueRef };
}

ObjectInfo Compiler::NamespaceScope::defineObjectInfo(ref_t reference, ExpressionAttribute mode, bool checkMode)
{
   ObjectInfo info = {};

   bool metaOne = ExpressionAttributes::test(mode, ExpressionAttribute::Meta);
   bool internOne = ExpressionAttributes::test(mode, ExpressionAttribute::Intern);

   if (reference) {
      if (metaOne) {
         // check if it is a meta symbol
         if (module->mapSection(reference | mskAttributeMapRef, true)) {
            info.kind = ObjectKind::AttributeDictionary;
            info.typeInfo = { V_DICTIONARY, V_INT32 };
            info.reference = reference;

            return info;
         }
         else if (module->mapSection(reference | mskStringMapRef, true)) {
            info.kind = ObjectKind::StringDictionary;
            info.typeInfo = { V_DICTIONARY, V_STRING };
            info.reference = reference;

            return info;
         }
         else if (module->mapSection(reference | mskTypeMapRef, true)) {
            info.kind = ObjectKind::TypeDictionary;
            info.typeInfo = { V_DICTIONARY, V_SYMBOL };
            info.reference = reference;

            return info;
         }
         else if (module->mapSection(reference | mskTypeListRef, true)) {
            info.kind = ObjectKind::TypeList;
            info.typeInfo = { V_OBJARRAY, V_SYMBOL };
            info.reference = reference;

            return info;
         }
         else if (intConstants.exist(reference)) {
            int value = intConstants.get(reference);

            info.kind = ObjectKind::IntLiteral;
            info.typeInfo = V_INT32;
            info.reference = ::mapIntConstant(moduleScope, value);
            info.extra = value;

            return info;
         }
         else {
            SymbolInfo symbolInfo;
            if (moduleScope->loadSymbolInfo(symbolInfo, reference)) {
               switch (symbolInfo.symbolType) {
                  case SymbolType::Singleton:
                     if (symbolInfo.valueRef)
                        return { ObjectKind::Singleton, { symbolInfo.typeRef }, symbolInfo.valueRef };
                     break;
                  case SymbolType::Constant:
                  case SymbolType::ConstantArray:
                     if (symbolInfo.valueRef) {
                        // HOTFIX : ingore declared but not defined constant
                        return defineConstant(symbolInfo);
                     }
                  default:
                     break;
               }
            }
         }
      }
      if (internOne) {
         // check if it is an internal procedure
         info.kind = ObjectKind::InternalProcedure;
         info.reference = reference;
      }
      else {
         if (checkMode && !metaOne) {
            ClassInfo classInfo;
            if (moduleScope->loadClassInfo(classInfo, reference, true) != 0) {
               // if it is an extension
               if (test(classInfo.header.flags, elExtension)) {
                  return { ObjectKind::Extension, { reference }, reference };
               }
               // if it is a stateless symbol
               else if (test(classInfo.header.flags, elStateless)) {
                  return { ObjectKind::Singleton, { reference }, reference };
               }
               // if it is a normal class
               // then the symbol is reference to the class class
               else if (test(classInfo.header.flags, elStandartVMT) && classInfo.header.classRef != 0) {
                  return { ObjectKind::Class, { classInfo.header.classRef }, reference };
               }
            }
            else {
               SymbolInfo symbolInfo;
               if (moduleScope->loadSymbolInfo(symbolInfo, reference)) {
                  switch (symbolInfo.symbolType) {
                     case SymbolType::Singleton:
                        return defineObjectInfo(symbolInfo.valueRef, mode, true);
                     case SymbolType::Constant:
                     case SymbolType::ConstantArray:
                        if (symbolInfo.valueRef) {
                           // HOTFIX : ingore declared but not defined constant
                           return defineConstant(symbolInfo);
                        }
                        break;
                     case SymbolType::Procedure:
                        return { ObjectKind::InternalCallback, { V_OBJECT }, reference };
                     case SymbolType::External:
                        return { ObjectKind::ExternalVar, { symbolInfo.typeRef }, symbolInfo.valueRef };
                     default:
                        break;
                  }
                  info.typeInfo = { symbolInfo.typeRef };
               }
            }
         }
         // otherwise it is a normal one
         info.kind = ObjectKind::Symbol;
         info.reference = reference;
      }
   }

   return info;
}

ObjectInfo Compiler::NamespaceScope::definePredefined(ref_t reference/*, ExpressionAttribute mode*/)
{
   switch (reference) {
      case V_NIL:
         return { ObjectKind::Nil, { reference, 0, true }, 0 };
      case V_DEFAULT:
         return { ObjectKind::Default, { reference }, 0 };
      case V_PROJECT_CONSTS:
         return MetaScope::mapProjectContants();
      default:
         return {};
   }
}

ref_t Compiler::NamespaceScope::resolveImplicitIdentifier(ustr_t identifier, bool referenceOne, bool innnerMost)
{
   ref_t reference = forwards.get(identifier);
   if (reference)
      return reference;

   reference = moduleScope->resolveImplicitIdentifier(*nsName, identifier, Visibility::Public);

   // check if it is an internal one
   if (!reference)
      reference = moduleScope->resolveImplicitIdentifier(*nsName, identifier, Visibility::Internal);

   // check if it is a private one for the inner most
   if (!reference && innnerMost)
      reference = moduleScope->resolveImplicitIdentifier(*nsName, identifier, Visibility::Private);

   if (!reference && !referenceOne)
      reference = moduleScope->resolveImportedIdentifier(identifier, &importedNs);

   if (reference)
      forwards.add(identifier, reference);

   return reference;
}

ref_t Compiler::NamespaceScope::mapNewIdentifier(ustr_t name, Visibility visibility)
{
   return moduleScope->mapNewIdentifier(*nsName, name, visibility);
}

ObjectInfo Compiler::NamespaceScope::mapIdentifier(ustr_t identifier, bool referenceOne, ExpressionAttribute mode)
{
   ref_t reference = 0;
   if (!referenceOne) {
      // try resolve as type-alias
      reference = moduleScope->aliases.get(identifier);
      if (isPrimitiveRef(reference))
         reference = 0;

      // try resolve as shortcut
      ObjectInfo shortcut = shortcuts.get(identifier);
      if (shortcut.kind != ObjectKind::Unknown)
         return shortcut;
   }

   if (!reference)
      reference = resolveImplicitIdentifier(identifier, referenceOne, !EAttrs::test(mode, EAttr::NestedNs));

   if (reference)
      return defineObjectInfo(reference, mode, true);

   if (parent == nullptr) {
      // outer most ns
      if (referenceOne) {
         if (isWeakReference(identifier)) {
            return mapWeakReference(identifier, false);
         }
         else {
            if (identifier.startsWith(*moduleScope->rootNs)) {
               // COMPILER MAGIC : recognize root namespace
               pos_t pos = moduleScope->rootNs.length_pos();
               if (identifier[pos] == '\'') {
                  ReferenceName fullName(module->name(), identifier + pos + 1);

                  return mapGlobal(*fullName, mode);
               }
            }

            return mapGlobal(identifier, mode);
         }
      }
      else {
         reference = moduleScope->predefined.get(identifier);
         if (reference)
            return definePredefined(reference/*, mode*/);
      }
   }

   return Scope::mapIdentifier(identifier, referenceOne, mode | EAttr::NestedNs);
}

ObjectInfo Compiler::NamespaceScope::mapGlobal(ustr_t identifier, ExpressionAttribute mode)
{
   if (isForwardReference(identifier)) {
      // if it is a forward reference
      return defineObjectInfo(moduleScope->mapFullReference(identifier, false), EAttr::None, false);
   }

   // if it is an existing full reference
   ref_t reference = moduleScope->mapFullReference(identifier, true);
   if (reference) {
      return defineObjectInfo(reference, mode, true);
   }
   // if it is a forward reference
   else return defineObjectInfo(moduleScope->mapFullReference(identifier, false), EAttr::None, false);
}

ObjectInfo Compiler::NamespaceScope::mapWeakReference(ustr_t identifier, bool directResolved)
{
   ref_t reference = 0;
   if (directResolved) {
      reference = moduleScope->mapWeakReference(identifier);
   }
   else reference = moduleScope->mapFullReference(identifier);

   return defineObjectInfo(reference, EAttr::None, true);
}

ObjectInfo Compiler::NamespaceScope::mapDictionary(ustr_t identifier, bool referenceOne, ExpressionAttribute mode)
{
   IdentifierString metaIdentifier(META_PREFIX, retrieveDictionaryOwner(*this, identifier, module->name(), mode), "@", identifier);
   metaIdentifier.replaceAll('\'', '@', 0);

   // check if it is a meta dictionary
   return mapIdentifier(*metaIdentifier, referenceOne, mode | EAttr::Meta);
}

ObjectInfo Compiler::NamespaceScope::mapType(SyntaxKey type, ustr_t identifier, TAttr/* mode*/)
{
   ObjectInfo identInfo = {};
   if (type == SyntaxKey::reference && isWeakReference(identifier)) {
      identInfo = mapWeakReference(identifier, false);
   }
   else if (type == SyntaxKey::globalreference) {
      identInfo = mapGlobal(identifier, EAttr::None);
   }
   else identInfo = mapIdentifier(identifier, type == SyntaxKey::reference, EAttr::None);

   return identInfo;
}

// --- Compiler::FieldScope ---

Compiler::FieldScope::FieldScope(Scope* parent, ustr_t fieldName)
   : Scope(parent), fieldName(fieldName)
{
}

// --- Compiler::MetaScope ---

Compiler::MetaScope::MetaScope(Scope* parent, ScopeLevel scopeLevel)
   : Scope(parent), scopeLevel(scopeLevel)
{
}

ObjectInfo Compiler::MetaScope::mapDecl()
{
   TemplateScope* tempScope = Scope::getScope<TemplateScope>(*this, ScopeLevel::Template);
   if (tempScope != nullptr) {
      return { ObjectKind::Template, { V_DECLARATION }, tempScope->reference };
   }

   MethodScope* methodScope = Scope::getScope<MethodScope>(*this, ScopeLevel::Method);
   if (methodScope != nullptr) {
      return { ObjectKind::Method, { V_DECLARATION }, methodScope->message };
   }

   FieldScope* fieldScope = Scope::getScope<FieldScope>(*this, ScopeLevel::Field);
   if (fieldScope != nullptr) {
      ref_t nameRef = module->mapConstant(fieldScope->fieldName);

      return { ObjectKind::Field, { V_DECLARATION }, nameRef };
   }

   ClassScope* classScope = Scope::getScope<ClassScope>(*this, ScopeLevel::Class);
   if (classScope != nullptr) {
      return { ObjectKind::Class, { V_DECLARATION }, classScope->reference };
   }

   SymbolScope* symbolScope = Scope::getScope<SymbolScope>(*this, ScopeLevel::Symbol);
   if (symbolScope != nullptr) {
      return { ObjectKind::Symbol, { V_DECLARATION }, symbolScope->reference };
   }

   ShortcutScope* shortcutScope = Scope::getScope<ShortcutScope>(*this, ScopeLevel::Shortcut);
   if (shortcutScope != nullptr) {
      return shortcutScope->shortcutInfo;
   }

   return {};
}

ObjectInfo Compiler::MetaScope :: mapProject()
{
   return { ObjectKind::ProjectInfo, { V_PROJECT_VARS }, 0 };
}

ObjectInfo Compiler::MetaScope :: mapProjectContants()
{
   return { ObjectKind::ProjectConstants, { V_PROJECT_CONSTS }, 0 };
}

ObjectInfo Compiler::MetaScope :: mapMember(ustr_t identifier)
{
   return parent->mapMember(identifier);
}

ObjectInfo Compiler::MetaScope::mapIdentifier(ustr_t identifier, bool referenceOne, ExpressionAttribute attr)
{
   if (!referenceOne) {
      if (moduleScope->declVar.compare(identifier)) {
         return mapDecl();
      }
      else if (moduleScope->projectVars.compare(identifier)) {
         return mapProject();
      }
      else if (moduleScope->projectConsts.compare(identifier)) {
         return mapProjectContants();
      }
      else {
         ObjectInfo retVal = {};
         if (EAttrs::testAndExclude(attr, EAttr::Superior) && parent->parent != nullptr) {
            retVal = parent->parent->mapDictionary(identifier, referenceOne, attr);
         }
         else retVal = mapDictionary(identifier, referenceOne, attr);
         if (retVal.kind == ObjectKind::Unknown) {
            return Scope::mapIdentifier(identifier, referenceOne, attr);
         }
         else return retVal;
      }
   }
   else return Scope::mapIdentifier(identifier, referenceOne, attr);
}

// --- Compiler::SourceScope ---

Compiler::SourceScope::SourceScope(Scope* parent, ref_t reference, Visibility visibility, bool debugInfo)
   : Scope(parent)
{
   this->reference = reference;
   this->visibility = visibility;
   this->withDebugInfo = debugInfo;
}

// --- Compiler::SymbolScope ---

Compiler::SymbolScope :: SymbolScope(Scope* ns, ref_t reference, Visibility visibility, bool withDebugInfo)
   : SourceScope(ns, reference, visibility, withDebugInfo), info({})
{
   type = SymbolKind::Normal;
   reserved1 = reserved2 = 0;
   reservedArgs = ns->moduleScope->minimalArgList;
}

void Compiler::SymbolScope::load()
{
   // save class meta data
   MemoryReader metaReader(moduleScope->module->mapSection(reference | mskMetaSymbolInfoRef, true), 0);
   info.load(&metaReader);
}

void Compiler::SymbolScope :: saveSymbolInfo(ModuleBase* module, SymbolInfo& info, ref_t reference)
{
   MemoryWriter metaWriter(module->mapSection(reference | mskMetaSymbolInfoRef, false), 0);
   info.save(&metaWriter);
}

void Compiler::SymbolScope::save()
{
   // save class meta data
   saveSymbolInfo(moduleScope->module, info, reference);
}

// --- Compiler::TemplateScope ---

Compiler::TemplateScope::TemplateScope(Scope* parent, ref_t reference, Visibility visibility, bool withDebugInfo)
   : SourceScope(parent, reference, visibility, withDebugInfo), nestedMode(false)
{
   type = TemplateType::None;
}

// --- Compiler::ClassScope ---

Compiler::ClassScope :: ClassScope(Scope* ns, ref_t reference, Visibility visibility, bool debugInfo)
   : SourceScope(ns, reference, visibility, debugInfo), nestedNamedClasses(0)
{
   info.header.flags = elStandartVMT;
   info.header.parentRef = moduleScope->buildins.superReference;
   extensionClassRef = 0;
   abstractMode = abstractBasedMode = false;
   extensionDispatcher = false;
   withPrivateField = false;
   withStaticConstructor = false;
}


mssg_t Compiler::ClassScope :: retrieveByRefHandlerInvoker(mssg_t byRefMessage)
{
   for (auto it = info.methods.start(); !it.eof(); ++it) {
      if ((*it).byRefHandler == byRefMessage)
         return it.key();
   }

   return 0;
}

bool Compiler::ClassScope :: resolveAutoType(ObjectInfo& targetInfo, TypeInfo typeInfo, int size, int extra)
{
   if (targetInfo.kind == ObjectKind::Field) {
      for (auto it = info.fields.start(); !it.eof(); ++it) {
         if ((*it).offset == (int)targetInfo.reference) {
            if ((*it).typeInfo.typeRef == V_AUTO) {
               (*it).typeInfo.typeRef = typeInfo.typeRef;
               (*it).typeInfo.elementRef = typeInfo.elementRef;

               targetInfo.typeInfo = typeInfo;

               return true;
            }
         }
      }
   }

   return Scope::resolveAutoType(targetInfo, typeInfo, size, extra);
}

static inline bool isPtr(ref_t typeRef)
{
   return typeRef == V_PTR32 || typeRef == V_PTR64;
}

static inline TargetMode defineTargetMode(TypeInfo typeInfo)
{
   if (!typeInfo.isPrimitive())
      return TargetMode::None;

   switch (typeInfo.typeRef) {
      case V_FUNC_PTR32:
      case V_FUNC_PTR64:
      case V_WINAPI_FUNC_PTR32:
         return TargetMode::External;
      default:
         return TargetMode::None;
   }
}

static inline ObjectInfo mapClassInfoField(ClassInfo& info, ustr_t identifier, ExpressionAttribute attr, bool ignoreFields)
{
   auto fieldInfo = info.fields.get(identifier);
   if (!ignoreFields && fieldInfo.offset >= 0) {
      bool readOnly = (test(info.header.flags, elReadOnlyRole) || FieldInfo::checkHint(fieldInfo, FieldHint::ReadOnly))
         && !EAttrs::test(attr, EAttr::InitializerScope);

      if (test(info.header.flags, elStructureRole)) {
         return { readOnly ? ObjectKind::ReadOnlyFieldAddress : ObjectKind::FieldAddress,
            fieldInfo.typeInfo, fieldInfo.offset, defineTargetMode(fieldInfo.typeInfo) };
      }
      else return { readOnly ? ObjectKind::ReadOnlyField : ObjectKind::Field,
         fieldInfo.typeInfo, fieldInfo.offset };
   }
   else if (!ignoreFields && fieldInfo.offset == -2) {
      bool readOnly = (test(info.header.flags, elReadOnlyRole) || FieldInfo::checkHint(fieldInfo, FieldHint::ReadOnly))
         && !EAttrs::test(attr, EAttr::InitializerScope);

      TypeInfo typeInfo = fieldInfo.typeInfo;
      typeInfo.constant = false; // !! HOTFIX : treat a constant embedded array like a normal one

      return { readOnly ? ObjectKind::ReadOnlySelfLocal : ObjectKind::SelfLocal, typeInfo, 1u, TargetMode::ArrayContent };
   }
   else {
      auto staticFieldInfo = info.statics.get(identifier);
      if (staticFieldInfo.valueRef) {
         if (staticFieldInfo.offset == 0) {
            return { ObjectKind::ClassConstant, staticFieldInfo.typeInfo, staticFieldInfo.valueRef };
         }
         else if (staticFieldInfo.offset < 0) {
            return {
               ObjectKind::StaticConstField,
               staticFieldInfo.typeInfo,
               staticFieldInfo.offset,
               (isPtr(staticFieldInfo.typeInfo.typeRef))
                  ? TargetMode::BoxingPtr : TargetMode::None
            };
         }
         else if (staticFieldInfo.offset == MID_OFFSET) {
            return { ObjectKind::StaticThreadField, staticFieldInfo.typeInfo, staticFieldInfo.valueRef };
         }
         else return { ObjectKind::StaticField, staticFieldInfo.typeInfo, staticFieldInfo.valueRef };
      }

      return {};
   }
}

ObjectInfo Compiler::ClassScope::mapField(ustr_t identifier, ExpressionAttribute attr)
{
   if (extensionClassRef) {
      ClassInfo targetInfo;
      moduleScope->loadClassInfo(targetInfo, extensionClassRef, false, false);

      return mapClassInfoField(targetInfo, identifier, attr, true);
   }
   else {
      if (withPrivateField) {
         auto retVal = mapPrivateField(identifier, attr);
         if (retVal.kind != ObjectKind::Unknown)
            return retVal;
      }

      return mapClassInfoField(info, identifier, attr, false);
   }
}

ObjectInfo Compiler::ClassScope::mapPrivateField(ustr_t identifier, ExpressionAttribute attr)
{
   IdentifierString privateName(identifier, "$");
   privateName.appendInt(info.inheritLevel);

   return mapClassInfoField(info, *privateName, attr, false);
}

ObjectInfo Compiler::ClassScope :: mapIdentifier(ustr_t identifier, bool referenceOne, ExpressionAttribute attr)
{
   if (!referenceOne) {
      ObjectInfo fieldInfo = mapField(identifier, attr);
      if (fieldInfo.kind != ObjectKind::Unknown)
         return fieldInfo;

      ref_t nestedRef = nestedNamedClasses.get(identifier);
      if (nestedRef) {
         NamespaceScope* nsScope = Scope::getScope<NamespaceScope>(*this, ScopeLevel::Namespace);

         return nsScope->defineObjectInfo(nestedRef, EAttr::None, true);
      }
   }
   return Scope::mapIdentifier(identifier, referenceOne, attr);
}

ObjectInfo Compiler::ClassScope::mapDictionary(ustr_t identifier, bool referenceOne, ExpressionAttribute mode)
{
   IdentifierString metaIdentifier(META_PREFIX, retrieveDictionaryOwner(*this, identifier, module->name(), mode), "@", identifier);
   metaIdentifier.append('$');
   metaIdentifier.append(module->resolveReference(reference));
   metaIdentifier.replaceAll('\'', '@', 0);

   // check if it is a meta dictionary
   auto retVal = mapIdentifier(*metaIdentifier, referenceOne, mode | EAttr::Meta);
   if (retVal.kind == ObjectKind::Unknown) {
      return Scope::mapDictionary(identifier, referenceOne, mode);
   }
   else return retVal;
}

ObjectInfo Compiler::ClassScope::mapMember(ustr_t identifier)
{
   return mapField(identifier, EAttr::InitializerScope);
}

ObjectInfo Compiler::ClassScope :: mapType(SyntaxKey type, ustr_t identifier, TAttr mode)
{
   if (type == SyntaxKey::identifier) {
      bool literalMode = (mode & TAttr::LiteralName) == TAttr::LiteralName;

      if (!literalMode && moduleScope->declType.compare(identifier)) {
         return ObjectInfo { ObjectKind::Class, { info.header.classRef }, reference };
      }
      else {
         ref_t nestedRef = nestedNamedClasses.get(identifier);
         if (nestedRef) {
            NamespaceScope* nsScope = Scope::getScope<NamespaceScope>(*this, ScopeLevel::Namespace);

            return nsScope->defineObjectInfo(nestedRef, EAttr::None, true);
         }
      }
   }

   return Scope::mapType(type, identifier, mode);
}

void Compiler::ClassScope::save()
{
   MemoryBase* section = moduleScope->mapSection(reference | mskMetaClassInfoRef, false);
   section->trim(0);

   // save class meta data
   MemoryWriter metaWriter(section);
   info.save(&metaWriter);
}

// --- ClassClassScope ---

Compiler::ClassClassScope::ClassClassScope(Scope* parent, ref_t reference, Visibility visibility, ClassInfo* classInfo, ref_t classInfoRef, bool debugInfo)
   : ClassScope(parent, reference, visibility, debugInfo),
   classInfo(classInfo), classInfoRef(classInfoRef)
{
}

ObjectInfo Compiler::ClassClassScope :: mapType(SyntaxKey type, ustr_t identifier, TAttr mode)
{
   bool literalMode = (mode & TAttr::LiteralName) == TAttr::LiteralName;


   // class attribute indicates to resolve the name directly
   if (type == SyntaxKey::identifier && !literalMode && moduleScope->declType.compare(identifier)) {
      return ObjectInfo{ ObjectKind::Class, { reference }, getProperClassRef() };
   }

   return ClassScope::mapType(type, identifier, mode);
}

ObjectInfo Compiler::ClassClassScope::mapField(ustr_t identifier, ExpressionAttribute attr)
{
   auto retVal = ClassScope::mapField(identifier, attr);
   if (retVal.kind == ObjectKind::Unknown) {
      retVal = mapClassInfoField(*classInfo, identifier, attr, true);
      // NOTE : override the class constant field - to proper reference it
      if (retVal.kind == ObjectKind::StaticConstField)
         retVal.kind = ObjectKind::ClassStaticConstField;
   }

   return retVal;
};

// --- Compiler::MethodScope ---

Compiler::MethodScope::MethodScope(SourceScope* parent) :
   Scope(parent),
   message(0),
   parameters({}),
   selfLocal(0),
   messageLocalAddress(0),
   reserved1(0),
   reserved2(0),
   reservedArgs(parent->moduleScope->minimalArgList),
   functionMode(false),
   closureMode(false),
   nestedMode(false),
   targetSelfMode(false),
   constructorMode(false),
   isEmbeddable(false),
   byRefReturnMode(false),
   isExtension(false)
{
}

bool Compiler::MethodScope::checkType(MethodHint type)
{
   return MethodInfo::checkType(info, type);
}

ObjectInfo Compiler::MethodScope :: mapSelf(bool memberMode, bool ownerClass)
{
   if (!memberMode) {
      if (isExtension) {
         ClassScope* classScope = Scope::getScope<ClassScope>(*this, ScopeLevel::Class);

         return { ObjectKind::Param, { classScope->extensionClassRef }, -1 };
      }
      return { ObjectKind::Param, { }, -1 };
   }
   else if (ownerClass && (closureMode || nestedMode)) {
      return parent->mapIdentifier(OWNER_VAR, false, EAttr::None);
   }
   else if (selfLocal != 0) {
      if (isEmbeddable) {
         return { ObjectKind::SelfBoxableLocal, { getClassRef(false) }, (ref_t)selfLocal, TargetMode::Conditional };
      }
      else return { ObjectKind::SelfLocal, { getClassRef(false) }, (ref_t)selfLocal };
   }
   else return {};
}

ObjectInfo Compiler::MethodScope::mapSuper()
{
   ClassScope* classScope = Scope::getScope<ClassScope>(*this, ScopeLevel::Class);

   return { ObjectKind::SuperLocal, { classScope->info.header.parentRef }, selfLocal };
}

ObjectInfo Compiler::MethodScope::mapParameter(ustr_t identifier, ExpressionAttribute attr)
{
   int prefix = functionMode ? 0 : -1;

   Parameter local = parameters.get(identifier);
   if (local.offset != -1) {
      bool byRef = local.typeInfo.typeRef == V_WRAPPER;
      bool outRef = local.typeInfo.typeRef == V_OUTWRAPPER;

      if (local.size > 0) {
         if (byRef) {
            return { ObjectKind::ByRefParamAddress, { local.typeInfo.elementRef }, prefix - local.offset, local.size };
         }
         else if (outRef) {
            return { ObjectKind::OutParamAddress, { local.typeInfo.elementRef }, prefix - local.offset, local.size };
         }
         else return { ObjectKind::ParamAddress, local.typeInfo, prefix - local.offset, TargetMode::Conditional };
      }
      else if (local.typeInfo.typeRef == V_ARGARRAY) {
         TargetMode mode = TargetMode::None;
         if (EAttrs::test(attr, EAttr::Variadic))
            mode = TargetMode::UnboxingVarArgument;

         return { ObjectKind::VArgParam, local.typeInfo, prefix - local.offset, mode };
      }
      else {
         if (byRef) {
            return { ObjectKind::ByRefParam, { local.typeInfo.elementRef }, prefix - local.offset };
         }
         else if (outRef) {
            return { ObjectKind::OutParam, { local.typeInfo.elementRef }, prefix - local.offset };
         }
         else return { ObjectKind::Param, local.typeInfo, prefix - local.offset };
      }
   }
   else return {};
}

ObjectInfo Compiler::MethodScope :: mapArgument(ustr_t identifier)
{
   if (moduleScope->selfVar.compare(identifier)) {
      return mapSelf(false);
   }
   return mapParameter(identifier, EAttr::None);
}

ObjectInfo Compiler::MethodScope::mapIdentifier(ustr_t identifier, bool referenceOne, ExpressionAttribute attr)
{
   if (!referenceOne) {
      auto paramInfo = mapParameter(identifier, attr);
      if (paramInfo.kind != ObjectKind::Unknown) {
         return paramInfo;
      }
      else if (moduleScope->selfVar.compare(identifier)) {
         if (targetSelfMode) {
            return mapSelf(false);
         }
         else if ((functionMode && !constructorMode) || closureMode || nestedMode) {
            if (EAttrs::test(attr, EAttr::RetrievingType)) {
               return mapClassSymbol(*this, getClassRef());
            }
            else return parent->mapIdentifier(OWNER_VAR, false, attr);
         }
         else return mapSelf();
      }
      else if (moduleScope->superVar.compare(identifier)) {
         if (functionMode || closureMode || nestedMode) {
            return parent->mapIdentifier(identifier, false, attr);
         }
         else return mapSuper();
      }
      else if (moduleScope->receivedVar.compare(identifier) && messageLocalAddress != 0) {
         return { ObjectKind::LocalAddress, { V_MESSAGE }, messageLocalAddress };
      }
   }

   if (constructorMode)
      attr = attr | EAttr::InitializerScope;

   return Scope::mapIdentifier(identifier, referenceOne, attr);
}

void Compiler::MethodScope::markAsAssigned(ObjectInfo object)
{
   int targetOffset = (functionMode ? 0 : -1) - (int)object.reference;

   if (object.kind == ObjectKind::OutParam || object.kind == ObjectKind::OutParamAddress) {
      for (auto it = parameters.start(); !it.eof(); ++it) {
         if ((*it).offset == targetOffset) {
            (*it).unassigned = false;
            return;
         }
      }
   }

   parent->markAsAssigned(object);
}

// --- Compiler::CodeScope ---

Compiler::CodeScope::CodeScope(MethodScope* parent)
   : Scope(parent), locals({}), localNodes({}), shortcuts({}), flowMode(CodeFlowMode::Normal)
{
   allocated1 = reserved1 = 0;
   allocated2 = reserved2 = 0;
   withRetStatement = false;
}

Compiler::CodeScope::CodeScope(CodeScope* parent)
   : Scope(parent), locals({}), localNodes({}), shortcuts({}), flowMode(CodeFlowMode::Normal)
{
   reserved1 = allocated1 = parent->allocated1;
   reserved2 = allocated2 = parent->allocated2;
   withRetStatement = false;

   copyVerifications(verifiedObjects, parent->verifiedObjects);
}

Compiler::CodeScope::CodeScope(SymbolScope* parent)
   : Scope(parent), locals({}), localNodes({}), shortcuts({}), flowMode(CodeFlowMode::Normal)
{
   allocated1 = reserved1 = 0;
   allocated2 = reserved2 = 0;
   withRetStatement = false;
}

ObjectInfo Compiler::CodeScope::mapLocal(ustr_t identifier)
{
   Parameter local = locals.get(identifier);
   if (local.offset != -1) {
      if (local.size > 0) {
         return { ObjectKind::LocalAddress, local.typeInfo, local.offset };
      }
      else return { ObjectKind::Local, local.typeInfo, local.offset };
   }
   else return {};
}

ObjectInfo Compiler::CodeScope::mapIdentifier(ustr_t identifier, bool referenceOne, ExpressionAttribute attr)
{
   if (EAttrs::testAndExclude(attr, EAttr::Superior)) {
      return parent->mapIdentifier(identifier, referenceOne, attr);
   }
   else if (EAttrs::testAndExclude(attr, EAttr::Class)) {
      NamespaceScope* scope = Scope::getScope<NamespaceScope>(*this, ScopeLevel::Namespace);

      return scope->mapIdentifier(identifier, referenceOne, attr);
   }

   ObjectInfo info = mapLocal(identifier);
   if (info.kind != ObjectKind::Unknown || EAttrs::test(attr, ExpressionAttribute::Local)) {
      return info;
   }

   info = shortcuts.get(identifier);
   if (info.kind != ObjectKind::Unknown)
      return info;

   return Scope::mapIdentifier(identifier, referenceOne, attr);
}

ObjectInfo Compiler::CodeScope::mapByRefReturnArg()
{
   MethodScope* scope = Scope::getScope<MethodScope>(*this, ScopeLevel::Method);

   auto retVal = scope->mapParameter(RETVAL_ARG, EAttr::None);
   retVal.typeInfo.nillable = scope->checkHint(MethodHint::Nillable);

   return retVal;
}

void Compiler::CodeScope::syncStack(MethodScope* methodScope) const
{
   if (methodScope->reserved1 < reserved1)
      methodScope->reserved1 = reserved1;

   if (methodScope->reserved2 < reserved2)
      methodScope->reserved2 = reserved2;
}

void Compiler::CodeScope::syncStack(SymbolScope* methodScope) const
{
   if (methodScope->reserved1 < reserved1)
      methodScope->reserved1 = reserved1;

   if (methodScope->reserved2 < reserved2)
      methodScope->reserved2 = reserved2;
}

void Compiler::CodeScope::syncStack(CodeScope* parentScope)
{
   if (allocated1 > reserved1)
      reserved1 = allocated1;

   if (allocated2 > reserved2)
      reserved2 = allocated2;

   if (parentScope->reserved1 < reserved1)
      parentScope->reserved1 = reserved1;

   if (parentScope->reserved2 < reserved2)
      parentScope->reserved2 = reserved2;

   parentScope->withRetStatement |= withRetStatement;
}

void Compiler::CodeScope::markAsAssigned(ObjectInfo object)
{
   if (object.kind == ObjectKind::Local || object.kind == ObjectKind::LocalAddress) {
      for (auto it = locals.start(); !it.eof(); ++it) {
         if ((*it).offset == (int)object.reference) {
            (*it).unassigned = false;
            return;
         }
      }
   }

   parent->markAsAssigned(object);
}

bool Compiler::CodeScope::resolveAutoType(ObjectInfo& info, TypeInfo typeInfo, int size, int extra)
{
   if (info.kind == ObjectKind::Local) {
      for (auto it = locals.start(); !it.eof(); ++it) {
         if ((*it).offset == (int)info.reference) {
            if ((*it).typeInfo.typeRef == V_AUTO) {
               (*it).typeInfo.typeRef = typeInfo.typeRef;
               (*it).typeInfo.elementRef = typeInfo.elementRef;
               (*it).size = size;
               // HOTFIX : update the reference if required
               if (size > 0) {
                  SyntaxNode terminal = localNodes.exclude((*it).offset);
                  localNodes.add(-(int)extra, terminal);

                  (*it).offset = extra;
                  info.reference = extra;
                  info.kind = ObjectKind::LocalAddress;
               }

               info.typeInfo = typeInfo;

               return true;
            }
         }
      }
   }

   return Scope::resolveAutoType(info, typeInfo, size, extra);
}

// --- Compiler::ExprScope ---

Compiler::ExprScope::ExprScope(SourceScope* parent)
   : Scope(parent), trackingClosureLocals(false), unboxingConflictFound(false), tempLocals({}), trackingLocals({})
{
   allocatedArgs = 0;
   tempAllocated2 = tempAllocated1 = 0;
}

Compiler::ExprScope::ExprScope(CodeScope* parent)
   : Scope(parent), trackingClosureLocals(false), unboxingConflictFound(false), tempLocals({}), trackingLocals({})
{
   allocatedArgs = 0;
   tempAllocated1 = parent->allocated1;
   tempAllocated2 = parent->allocated2;
}

int Compiler::ExprScope::newTempLocal()
{
   tempAllocated1++;

   return tempAllocated1;
}

ObjectInfo Compiler::ExprScope :: mapIdentifier(ustr_t identifier, bool referenceOne, ExpressionAttribute attr)
{
   ObjectInfo info = Scope::mapIdentifier(identifier, referenceOne, attr);
   if (unboxingConflictFound && !trackingClosureLocals && info.kind != ObjectKind::Unknown) {
      ObjectKey key = { info.kind, info.reference };

      ObjectInfo temp = tempLocals.get(key);
      switch (temp.mode) {
         case TargetMode::RefUnboxingRequired:
         case TargetMode::LocalAddressUnboxingRequired:
            return temp;
         default:
            break;
      }
   }

   return info;
}

ObjectInfo Compiler::ExprScope::mapGlobal(ustr_t globalReference, ExpressionAttribute mode)
{
   NamespaceScope* nsScope = Scope::getScope<NamespaceScope>(*this, ScopeLevel::Namespace);

   return nsScope->mapGlobal(globalReference, mode);
}

ObjectInfo Compiler::ExprScope::mapMember(ustr_t identifier)
{
   MethodScope* methodScope = Scope::getScope<MethodScope>(*this, ScopeLevel::Method);
   if (methodScope != nullptr && moduleScope->selfVar.compare(identifier)) {
      return methodScope->mapSelf();
   }

   ClassScope* classScope = Scope::getScope<ClassScope>(*this, ScopeLevel::Class);
   if (classScope) {
      return classScope->mapField(identifier, (methodScope != nullptr && methodScope->constructorMode) ? EAttr::InitializerScope : EAttr::None);
   }

   return Scope::mapMember(identifier);
}

void Compiler::ExprScope::syncStack()
{
   CodeScope* codeScope = Scope::getScope<CodeScope>(*this, Scope::ScopeLevel::Code);
   if (codeScope != nullptr) {
      if (codeScope->reserved1 < tempAllocated1)
         codeScope->reserved1 = tempAllocated1;

      if (codeScope->reserved2 < tempAllocated2)
         codeScope->reserved2 = tempAllocated2;

      if (tempAllocated1 < codeScope->allocated1)
         tempAllocated1 = codeScope->allocated1;

      if (tempAllocated2 < codeScope->allocated2)
         tempAllocated2 = codeScope->allocated2;

      MethodScope* methodScope = Scope::getScope<MethodScope>(*this, ScopeLevel::Method);
      if (methodScope != nullptr) {
         methodScope->reservedArgs = _max(methodScope->reservedArgs, allocatedArgs);
      }
   }
   else {
      SymbolScope* symbolScope = Scope::getScope<SymbolScope>(*this, ScopeLevel::Symbol);
      if (symbolScope != nullptr) {
         symbolScope->reservedArgs = _max(symbolScope->reservedArgs, allocatedArgs);
         if (symbolScope->reserved1 < tempAllocated1)
            symbolScope->reserved1 = tempAllocated1;
      }
   }
}

void Compiler::ExprScope :: commitTempStack(int& prevAllocated1, int& prevAllocated2)
{
   CodeScope* codeScope = Scope::getScope<CodeScope>(*this, Scope::ScopeLevel::Code);
   if (codeScope != nullptr) {
      prevAllocated1 = codeScope->allocated1;
      prevAllocated2 = codeScope->allocated2;

      if (codeScope->reserved1 > codeScope->allocated1)
         codeScope->allocated1 = codeScope->reserved1;

      if (codeScope->reserved2 > codeScope->allocated2)
         codeScope->allocated2 = codeScope->reserved2;
   }
}

void Compiler::ExprScope :: freeTempStack(int prevAllocated1, int prevAllocated2)
{
   CodeScope* codeScope = Scope::getScope<CodeScope>(*this, Scope::ScopeLevel::Code);
   if (codeScope != nullptr) {
      codeScope->allocated1 = prevAllocated1;
      codeScope->allocated2 = prevAllocated2;
   }
}

// --- Compiler::InlineScope ---

ObjectInfo Compiler::InlineScope :: mapMember(ustr_t)
{
   return {}; // NOTE inline code has no access to class members
}

ObjectInfo Compiler::InlineScope :: mapIdentifier(ustr_t identifier, bool referenceOne, EAttr attrs)
{
   if (!referenceOne) {
      ObjectInfo retVal = arguments.get(identifier);
      if (retVal.kind != ObjectKind::Unknown)
         return retVal;
   }
   
   return ns->mapIdentifier(identifier, referenceOne, attrs);
}

// --- Compiler::InlineClassScope ---

Compiler::InlineClassScope::InlineClassScope(ExprScope* owner, ref_t reference, bool debugInfo)
   : ClassScope(owner, reference, Visibility::Internal, debugInfo),
   outers({}), expectedRef(0)
{
}

static inline void mapNewField(ClassInfo::FieldMap& fields, ustr_t name, FieldInfo info)
{
   if (!fields.exist(name)) {
      fields.add(name, info);
   }
}

ObjectInfo Compiler::InlineClassScope::mapMember(ustr_t identifier)
{
   if (moduleScope->selfVar.compare(identifier)) {
      auto outer = mapSelf();

      return { ObjectKind::OuterSelf, outer.outerObject.typeInfo, outer.reference };
   }

   return mapField(identifier, EAttr::None);
}

Compiler::InlineClassScope::Outer Compiler::InlineClassScope :: mapSelf()
{
   Outer ownerVar = outers.get(*moduleScope->selfVar);
   // if owner reference is not yet mapped, add it
   if (ownerVar.outerObject.kind == ObjectKind::Unknown) {
      ownerVar.reference = info.fields.count();

      ownerVar.outerObject = parent->mapIdentifier(*moduleScope->selfVar, false, EAttr::None);
      if (ownerVar.outerObject.kind == ObjectKind::Unknown) {
         // HOTFIX : if it is a singleton nested class
         ownerVar.outerObject = { ObjectKind::SelfLocal, {}, 1 };
      }
      else if (ownerVar.outerObject.kind == ObjectKind::SelfLocal) {
         ownerVar.outerObject.typeInfo.typeRef = ((ExprScope*)parent)->getClassRef(false);
      }

      outers.add(*moduleScope->selfVar, ownerVar);
      mapNewField(info.fields, *moduleScope->selfVar, FieldInfo{ (int)ownerVar.reference, ownerVar.outerObject.typeInfo, false, false });
   }

   return ownerVar;
}

Compiler::InlineClassScope::Outer Compiler::InlineClassScope::mapOwner()
{
   Outer ownerVar = outers.get(OWNER_VAR);
   if (ownerVar.outerObject.kind == ObjectKind::Unknown) {
      ownerVar.outerObject = parent->mapIdentifier(OWNER_VAR, false, EAttr::None);
      if (ownerVar.outerObject.kind != ObjectKind::Unknown) {
         ownerVar.reference = info.fields.count();

         outers.add(OWNER_VAR, ownerVar);
         mapNewField(info.fields, OWNER_VAR, FieldInfo{ (int)ownerVar.reference, ownerVar.outerObject.typeInfo });
      }
      else return mapSelf();
   }

   return ownerVar;
}

Compiler::InlineClassScope::Outer Compiler::InlineClassScope::mapParent()
{
   Outer parentVar = outers.get(PARENT_VAR);
   if (parentVar.outerObject.kind == ObjectKind::Unknown) {
      parentVar.reference = info.fields.count();
      ExprScope* exprScope = Scope::getScope<ExprScope>(*parent, ScopeLevel::Expr);
      if (exprScope) {
         parentVar.outerObject = exprScope->mapSelf();

         outers.add(PARENT_VAR, parentVar);
         mapNewField(info.fields, PARENT_VAR, FieldInfo{ (int)parentVar.reference, parentVar.outerObject.typeInfo });
      }
      else parentVar = mapOwner();
   }

   return parentVar;
}

ObjectInfo Compiler::InlineClassScope::mapIdentifier(ustr_t identifier, bool referenceOne, ExpressionAttribute attr)
{
   if (identifier.compare(OWNER_VAR)) {
      Outer owner = mapOwner();

      return { ObjectKind::OuterSelf, owner.outerObject.typeInfo, owner.reference };
   }
   else {
      Outer outer = outers.get(identifier);
      if (outer.reference != INVALID_REF) {
         if (outer.outerObject.kind == ObjectKind::TempLocal && outer.outerObject.mode == TargetMode::RefUnboxingRequired) {
            return { ObjectKind::OuterField, outer.outerObject.typeInfo, outer.reference, TargetMode::RefUnboxingRequired };
         }
         else if (outer.outerObject.kind == ObjectKind::TempLocal && outer.outerObject.mode == TargetMode::LocalAddressUnboxingRequired) {
            // NOTE : recognize the updatable captured variable
            return { ObjectKind::Outer, outer.outerObject.typeInfo, outer.reference, TargetMode::LocalAddressUnboxingRequired };
         }
         else return { ObjectKind::Outer, outer.outerObject.typeInfo, outer.reference, outer.outerObject.reference };
      }
      else {
         outer.outerObject = parent->mapIdentifier(identifier, referenceOne, attr);
         switch (outer.outerObject.kind) {
            case ObjectKind::Field:
            case ObjectKind::ReadOnlyField:
            {
               // handle outer fields in a special way: save only self
               Outer owner = mapParent();

               return { ObjectKind::OuterField, outer.outerObject.typeInfo, owner.reference, outer.outerObject.reference };
            }
            case ObjectKind::Param:
            case ObjectKind::ParamAddress:
            case ObjectKind::Local:
            case ObjectKind::TempLocal:
            case ObjectKind::Outer:
            case ObjectKind::OuterField:
            case ObjectKind::OuterSelf:
            case ObjectKind::SuperLocal:
            case ObjectKind::SelfLocal:
            case ObjectKind::LocalAddress:
            case ObjectKind::FieldAddress:
            case ObjectKind::ReadOnlyFieldAddress:
            {
               // map if the object is outer one
               outer.reference = info.fields.count();

               outers.add(identifier, outer);
               mapNewField(info.fields, identifier, FieldInfo{ (int)outer.reference, outer.outerObject.typeInfo });

               if (outer.outerObject.kind == ObjectKind::OuterSelf) {
                  return { ObjectKind::OuterSelf, outer.outerObject.typeInfo, outer.reference };
               }
               else if (outer.outerObject.kind == ObjectKind::TempLocal && outer.outerObject.mode == TargetMode::RefUnboxingRequired) {
                  // NOTE : recognize the updatable captured variable
                  return { ObjectKind::OuterField, outer.outerObject.typeInfo, outer.reference, TargetMode::RefUnboxingRequired };
               }
               else if (outer.outerObject.kind == ObjectKind::TempLocal && outer.outerObject.mode == TargetMode::LocalAddressUnboxingRequired) {
                  // NOTE : recognize the updatable captured variable
                  return { ObjectKind::Outer, outer.outerObject.typeInfo, outer.reference, TargetMode::LocalAddressUnboxingRequired };
               }
               else return { ObjectKind::Outer, outer.outerObject.typeInfo, outer.reference };
            }
            case ObjectKind::Unknown:
            {
               // check if there is inherited fields
               ObjectInfo fieldInfo = mapField(identifier, EAttr::None);
               if (fieldInfo.kind != ObjectKind::Unknown) {
                  return fieldInfo;
               }
               else return outer.outerObject;
            }
            default:
               return outer.outerObject;
         }
      }
   }
}

bool Compiler::InlineClassScope::markAsPresaved(ObjectInfo object)
{
   if (object.kind == ObjectKind::Outer || (object.kind == ObjectKind::OuterField && object.mode == TargetMode::RefUnboxingRequired)) {
      auto it = outers.start();
      while (!it.eof()) {
         if ((*it).reference == object.reference) {
            switch ((*it).outerObject.kind) {
               case ObjectKind::Local:
               case ObjectKind::TempLocal:
               case ObjectKind::LocalAddress:
                  (*it).updated = true;

                  return true;
               case ObjectKind::Outer:
               {
                  InlineClassScope* closure = (InlineClassScope*)parent->getScope(Scope::ScopeLevel::Class);
                  if (closure->markAsPresaved((*it).outerObject)) {
                     (*it).updated = true;

                     return true;
                  }
                  else return false;
               }
               default:
                  break;
            }
         }

         it++;
      }
   }

   return false;
}

// --- Compiler::StatemachineClassScope ---

Compiler::StatemachineClassScope::StatemachineClassScope(ExprScope* owner, ref_t reference, bool asyncMode, bool withDebugInfo)
   : InlineClassScope(owner, reference, withDebugInfo), contextSize(0), typeRef(0), resultRef(0), asyncMode(asyncMode), localMappings(-1)
{
}

ObjectInfo Compiler::StatemachineClassScope :: mapCurrentField()
{
   // !! HOTFIX : take the second declared field
   if (info.fields.count() < 2)
      return {};

   auto it = info.fields.start();
   it++;
   ustr_t fieldName = it.key();

   return mapField(fieldName, EAttr::None);
}

// --- Compiler::Preparator ---

ustr_t Compiler::Preparator :: resolveForward(ustr_t forward)
{
   ustr_t resolved = forwardResolver->resolveForward(forward);
   if (emptystr(resolved) && (compiler->_verbose || compiler->_strictMapping)) {
      compiler->_errorProcessor->info(errUnresolvedForward, forward);

      if (compiler->_strictMapping)
         throw AbortError();
   }

   return resolved;
}

ref_t Compiler::Preparator :: safeMapReference(ustr_t forward)
{
   ustr_t resolved = resolveForward(forward);
   if (!resolved.empty()) {
      if (moduleScope->isStandardOne()) {
         return moduleScope->module->mapReference(resolved + getlength(STANDARD_MODULE));
      }
      else return moduleScope->module->mapReference(resolved);
      //else return ImportHelper::importReference(moduleScope->module, resolved);
   }
   else return 0;
}

ref_t Compiler::Preparator :: mapReference(ustr_t forward)
{
   ustr_t resolved = resolveForward(forward);
   if (!resolved.empty()) {
      return moduleScope->module->mapReference(resolved);
   }
   else return 0;
}

ref_t Compiler::Preparator :: safeMapWeakReference(ustr_t forward)
{
   ustr_t resolved = resolveForward(forward);
   if (!emptystr(resolved)) {
      // HOTFIX : for the standard module the references should be mapped forcefully
      if (moduleScope->isStandardOne()) {
         return moduleScope->module->mapReference(resolved + getlength(STANDARD_MODULE), false);
      }
      else return moduleScope->module->mapReference(resolved, false);
   }
   else return 0;
}

void Compiler::Preparator :: mapBuildinReferences()
{
   // cache the frequently used references
   moduleScope->buildins.superReference = safeMapReference(SUPER_FORWARD);
   moduleScope->buildins.nilValueReference = safeMapReference(NILVALUE_FORWARD);
   moduleScope->buildins.intReference = safeMapReference(INTLITERAL_FORWARD);
   moduleScope->buildins.longReference = safeMapReference(LONGLITERAL_FORWARD);
   moduleScope->buildins.realReference = safeMapReference(REALLITERAL_FORWARD);
   moduleScope->buildins.floatReference = safeMapReference(FLOATLITERAL_FORWARD);
   moduleScope->buildins.shortReference = safeMapReference(INT16LITERAL_FORWARD);
   moduleScope->buildins.ushortReference = safeMapReference(UINT16LITERAL_FORWARD);
   moduleScope->buildins.int8Reference = safeMapReference(INT8LITERAL_FORWARD);
   moduleScope->buildins.uint8Reference = safeMapReference(UINT8LITERAL_FORWARD);
   moduleScope->buildins.literalReference = safeMapReference(LITERAL_FORWARD);
   moduleScope->buildins.wideReference = safeMapReference(WIDELITERAL_FORWARD);
   moduleScope->buildins.messageReference = safeMapReference(MESSAGE_FORWARD);
   moduleScope->buildins.messageNameReference = safeMapReference(MESSAGE_NAME_FORWARD);
   moduleScope->buildins.extMessageReference = safeMapReference(EXT_MESSAGE_FORWARD);
   moduleScope->buildins.wrapperTemplateReference = safeMapReference(WRAPPER_FORWARD);
   moduleScope->buildins.outWrapperTemplateReference = safeMapReference(OUT_WRAPPER_FORWARD);
   moduleScope->buildins.arrayTemplateReference = safeMapReference(ARRAY_FORWARD);
   moduleScope->buildins.constArrayTemplateReference = safeMapReference(CONST_ARRAY_FORWARD);
   moduleScope->buildins.argArrayTemplateReference = safeMapReference(VARIADIC_ARRAY_FORWARD);
   moduleScope->buildins.nullableTemplateReference = safeMapReference(NULLABLE_FORWARD);

   moduleScope->buildins.closureTemplateReference = safeMapWeakReference(CLOSURE_FORWARD);
   moduleScope->buildins.tupleTemplateReference = safeMapWeakReference(TUPLE_FORWARD);
   moduleScope->buildins.yielditTemplateReference = safeMapWeakReference(YIELDIT_FORWARD);
   moduleScope->buildins.asyncStatemachineReference = safeMapWeakReference(ASYNCIT_FORWARD);
   moduleScope->buildins.lazyExpressionReference = safeMapWeakReference(LAZY_FORWARD);
   moduleScope->buildins.uintReference = safeMapReference(UINT_FORWARD);
   moduleScope->buildins.pointerReference = safeMapReference(PTR_FORWARD);
   moduleScope->buildins.taskReference = safeMapReference(TASK_FORWARD);
   moduleScope->buildins.dispatchNCastReference = mapReference(CAST_DISPATCHER_FUN_FORWARD);

   moduleScope->branchingInfo.typeRef = safeMapReference(BOOL_FORWARD);
   moduleScope->branchingInfo.trueRef = safeMapReference(TRUE_FORWARD);
   moduleScope->branchingInfo.falseRef = safeMapReference(FALSE_FORWARD);
}

void Compiler::Preparator :: mapBuildinMessages()
{
   // cache the frequently used messages
   moduleScope->buildins.dispatch_message = encodeMessage(
      moduleScope->module->mapAction(DISPATCH_MESSAGE, 0, false), 1, 0);
   moduleScope->buildins.constructor_message =
      encodeMessage(moduleScope->module->mapAction(CONSTRUCTOR_MESSAGE, 0, false),
         0, FUNCTION_MESSAGE);
   moduleScope->buildins.cast_dispatch_message = encodeMessage(
      moduleScope->module->mapAction(CAST_DISPATCH_MESSAGE, 0, false), 2, 0);
   moduleScope->buildins.protected_constructor_message =
      encodeMessage(moduleScope->module->mapAction(CONSTRUCTOR_MESSAGE2, 0, false),
         0, FUNCTION_MESSAGE);
   moduleScope->buildins.init_message =
      encodeMessage(moduleScope->module->mapAction(INIT_MESSAGE, 0, false),
         1, STATIC_MESSAGE);
   moduleScope->buildins.static_init_message =
      encodeMessage(moduleScope->module->mapAction(CLASS_INIT_MESSAGE, 0, false),
         0, STATIC_MESSAGE | FUNCTION_MESSAGE);
   moduleScope->buildins.invoke_message = encodeMessage(
      moduleScope->module->mapAction(INVOKE_MESSAGE, 0, false), 1, FUNCTION_MESSAGE);
   moduleScope->buildins.add_message =
      encodeMessage(moduleScope->module->mapAction(ADD_MESSAGE, 0, false),
         2, 0);
   moduleScope->buildins.sub_message =
      encodeMessage(moduleScope->module->mapAction(SUB_MESSAGE, 0, false),
         2, 0);
   moduleScope->buildins.mul_message =
      encodeMessage(moduleScope->module->mapAction(MUL_MESSAGE, 0, false),
         2, 0);
   moduleScope->buildins.div_message =
      encodeMessage(moduleScope->module->mapAction(DIV_MESSAGE, 0, false),
         2, 0);
   moduleScope->buildins.band_message =
      encodeMessage(moduleScope->module->mapAction(BAND_MESSAGE, 0, false),
         2, 0);
   moduleScope->buildins.bor_message =
      encodeMessage(moduleScope->module->mapAction(BOR_MESSAGE, 0, false),
         2, 0);
   moduleScope->buildins.shl_message =
      encodeMessage(moduleScope->module->mapAction(SHL_MESSAGE, 0, false),
         2, 0);
   moduleScope->buildins.shr_message =
      encodeMessage(moduleScope->module->mapAction(SHR_MESSAGE, 0, false),
         2, 0);
   moduleScope->buildins.bxor_message =
      encodeMessage(moduleScope->module->mapAction(BXOR_MESSAGE, 0, false),
         2, 0);
   moduleScope->buildins.and_message =
      encodeMessage(moduleScope->module->mapAction(AND_MESSAGE, 0, false),
         2, 0);
   moduleScope->buildins.or_message =
      encodeMessage(moduleScope->module->mapAction(OR_MESSAGE, 0, false),
         2, 0);
   moduleScope->buildins.xor_message =
      encodeMessage(moduleScope->module->mapAction(XOR_MESSAGE, 0, false),
         2, 0);
   moduleScope->buildins.refer_message =
      encodeMessage(moduleScope->module->mapAction(REFER_MESSAGE, 0, false),
         2, 0);
   moduleScope->buildins.set_refer_message =
      encodeMessage(moduleScope->module->mapAction(SET_REFER_MESSAGE, 0, false),
         3, 0);
   moduleScope->buildins.if_message =
      encodeMessage(moduleScope->module->mapAction(IF_MESSAGE, 0, false),
         2, 0);
   moduleScope->buildins.iif_message =
      encodeMessage(moduleScope->module->mapAction(IIF_MESSAGE, 0, false),
         3, 0);
   moduleScope->buildins.equal_message =
      encodeMessage(moduleScope->module->mapAction(EQUAL_MESSAGE, 0, false),
         2, 0);
   moduleScope->buildins.not_message =
      encodeMessage(moduleScope->module->mapAction(NOT_MESSAGE, 0, false),
         1, PROPERTY_MESSAGE);
   moduleScope->buildins.negate_message =
      encodeMessage(moduleScope->module->mapAction(NEGATE_MESSAGE, 0, false),
         1, PROPERTY_MESSAGE);
   moduleScope->buildins.value_message =
      encodeMessage(moduleScope->module->mapAction(VALUE_MESSAGE, 0, false),
         1, PROPERTY_MESSAGE);
   moduleScope->buildins.default_message =
      encodeMessage(moduleScope->module->mapAction(DEFAULT_MESSAGE, 0, false),
         1, PROPERTY_MESSAGE);
   moduleScope->buildins.bnot_message =
      encodeMessage(moduleScope->module->mapAction(BNOT_MESSAGE, 0, false),
         1, PROPERTY_MESSAGE);
   moduleScope->buildins.notequal_message =
      encodeMessage(moduleScope->module->mapAction(NOTEQUAL_MESSAGE, 0, false),
         2, 0);
   moduleScope->buildins.less_message =
      encodeMessage(moduleScope->module->mapAction(LESS_MESSAGE, 0, false),
         2, 0);
   moduleScope->buildins.notless_message =
      encodeMessage(moduleScope->module->mapAction(NOTLESS_MESSAGE, 0, false),
         2, 0);
   moduleScope->buildins.greater_message =
      encodeMessage(moduleScope->module->mapAction(GREATER_MESSAGE, 0, false),
         2, 0);
   moduleScope->buildins.notgreater_message =
      encodeMessage(moduleScope->module->mapAction(NOTGREATER_MESSAGE, 0, false),
         2, 0);
}

void Compiler::Preparator :: mapBuildinVariable()
{
   // cache self variable
   auto retriever = [](ref_t reference, ustr_t/* key*/, ref_t current)
      {
         return current == reference;
      };

   moduleScope->selfVar.copy(moduleScope->predefined.retrieve<ref_t>("@self", V_SELF_VAR,
      retriever));
   moduleScope->declVar.copy(moduleScope->predefined.retrieve<ref_t>("@decl", V_DECL_VAR,
      retriever));
   moduleScope->projectVars.copy(moduleScope->predefined.retrieve<ref_t>("@project_vars", V_PROJECT_VARS,
      retriever));
   moduleScope->superVar.copy(moduleScope->predefined.retrieve<ref_t>("@super", V_SUPER_VAR,
      retriever));
   moduleScope->receivedVar.copy(moduleScope->predefined.retrieve<ref_t>("@received", V_RECEIVED_VAR,
      retriever));
   moduleScope->declType.copy(moduleScope->predefined.retrieve<ref_t>("@decl_type", V_DECL_TYPE,
      retriever));
   moduleScope->rootNs.copy(moduleScope->predefined.retrieve<ref_t>("@root_ns", V_ROOT_NS,
      retriever));
   moduleScope->projectConsts.copy(moduleScope->predefined.retrieve<ref_t>("@project_consts", V_ROOT_NS,
      retriever));
}

// --- Compiler ---

Compiler::Compiler(
   PresenterBase* presenter,
   ErrorProcessor* errorProcessor,
   TemplateProssesorBase* templateProcessor,
   CompilerLogic* compilerLogic)
{
   _presenter = presenter;
   _logic = compilerLogic;
   _errorProcessor = errorProcessor;
   _templateProcessor = templateProcessor;

   _optMode = false;
   _tapeOptMode = false;
   _withMethodParamInfo = false;
   _withConditionalBoxing = false;
   _evaluateOp = false;
   _verbose = false;
   _noValidation = false;
   _withDebugInfo = true;
   _strictTypeEnforcing = false;
   _nullableTypeWarning = false;
   _trackingUnassigned = false;
   _checkHiddenDeclaration = false;
   _strictMapping = DEFAULT_STRICT_MAPPING;

   _lookaheadOptMode = true; // !! temporal

}

bool Compiler::isClassClassOperation(Scope& scope, ObjectInfo target)
{
   if (target.kind == ObjectKind::Param || target.kind == ObjectKind::ParamAddress) {
      ClassScope* classScope = Scope::getScope<ClassScope>(scope, Scope::ScopeLevel::Class);
      if (classScope && classScope->isClassClass()) {
         return target.typeInfo.typeRef == (static_cast<ClassClassScope*>(classScope))->getProperClassRef();
      }
   }

   return false;
}

static inline ref_t resolveDictionaryMask(TypeInfo typeInfo)
{
   if (typeInfo.typeRef == V_DICTIONARY) {
      switch (typeInfo.elementRef) {
         case V_INT32:
            return mskAttributeMapRef;
         case V_STRING:
            return mskStringMapRef;
         case V_SYMBOL:
            return mskTypeMapRef;
         default:
            break;
      }
   }
   else if (typeInfo.typeRef == V_STRINGOBJ) {
      switch (typeInfo.elementRef) {
         case V_SYMBOL:
            return mskTypeListRef;
         default:
            break;
      }
   }

   return 0;
}

static inline void defineUserFriendClassName(IdentifierString& output, ref_t reference, ModuleBase* module)
{
   output.copy(module->resolveReference(reference));

   ustr_t s = *output;
   size_t index = s.findStr(PRIVATE_PREFIX_NS);
   if (index != NOTFOUND_POS) {
      output.cut(index, strlen(PRIVATE_PREFIX_NS));
      output.insert("private ", 0);
   }

   index = s.findStr(TEMPLATE_PREFIX);
   if (index != NOTFOUND_POS) {
      output.cut(index, strlen(TEMPLATE_PREFIX));

      size_t start = s.findStr("#");
      index = s.findSubStr(start, "&", getlength(s) - start);
      output.cut(start, index - start + 1);

      output.insert("<", start);
      output.append(">");

      output.replaceAll('@', '\'', 0);
      output.replaceAll('&', ',', 0);
   }
}

void Compiler :: printErrorWithClassInfo(Scope& scope, SyntaxNode node, ref_t targerRef, ref_t sourceRef, int error)
{
   if (_verbose) {
      ustr_t targetName = targerRef ? scope.module->resolveReference(targerRef) : nullptr;
      ustr_t sourceName = sourceRef ? scope.module->resolveReference(sourceRef) : nullptr;

      if (!targetName.empty())
         _errorProcessor->info(infoTargetClass, targetName);
      if (!sourceName.empty())
         _errorProcessor->info(infoSourceClass, sourceName);
   }

   IdentifierString className;
   defineUserFriendClassName(className, targerRef, scope.module);

   scope.raiseError(error, node, *className);
}

ref_t Compiler :: mapNewTerminal(Scope& scope, ustr_t prefix, SyntaxNode nameNode, ustr_t postfix,
   Visibility visibility, bool ignoreDuplicates)
{
   if (nameNode == SyntaxKey::Name) {
      SyntaxNode terminal = nameNode.firstChild(SyntaxKey::TerminalMask);
      ustr_t name = terminal.identifier();

      ref_t reference = 0;
      if (!prefix.empty() || !postfix.empty()) {
         IdentifierString nameWithFixes(prefix, name, postfix);

         reference = scope.mapNewIdentifier(*nameWithFixes, visibility);
      }
      else reference = scope.mapNewIdentifier(name, visibility);

      nameNode.setArgumentReference(reference);

      NamespaceScope* nsScope = Scope::getScope<NamespaceScope>(scope, Scope::ScopeLevel::Namespace);

      // verify if the name is unique
      if (visibility == Visibility::Public) {
         ref_t dup = scope.moduleScope->resolveImplicitIdentifier(*nsScope->nsName, name, Visibility::Internal);
         if (!dup)
            dup = scope.moduleScope->resolveImplicitIdentifier(*nsScope->nsName, name, Visibility::Private);

         if (dup)
            reference = dup;
      }
      else if (visibility == Visibility::Internal) {
         ref_t dup = scope.moduleScope->resolveImplicitIdentifier(*nsScope->nsName, name, Visibility::Public);
         if (!dup)
            dup = scope.moduleScope->resolveImplicitIdentifier(*nsScope->nsName, name, Visibility::Private);

         if (dup)
            reference = dup;
      }
      else if (visibility == Visibility::Private) {
         ref_t dup = scope.moduleScope->resolveImplicitIdentifier(*nsScope->nsName, name, Visibility::Public);
         if (!dup)
            dup = scope.moduleScope->resolveImplicitIdentifier(*nsScope->nsName, name, Visibility::Internal);

         if (dup)
            reference = dup;
      }

      if (!ignoreDuplicates) {
         // check for duplicates
         if (scope.module->mapSection(reference | mskTypeListRef, true))
            scope.raiseError(errDuplicatedSymbol, nameNode.firstChild(SyntaxKey::TerminalMask));

         if (scope.module->mapSection(reference | mskTypeMapRef, true))
            scope.raiseError(errDuplicatedSymbol, nameNode.firstChild(SyntaxKey::TerminalMask));

         if (scope.module->mapSection(reference | mskSymbolRef, true))
            scope.raiseError(errDuplicatedSymbol, nameNode.firstChild(SyntaxKey::TerminalMask));

         if (scope.module->mapSection(reference | mskSyntaxTreeRef, true))
            scope.raiseError(errDuplicatedSymbol, nameNode.firstChild(SyntaxKey::TerminalMask));
      }

      return reference;
   }
   else throw InternalError(errFatalError);
}

mssg_t Compiler::mapMethodName(MethodScope& scope, pos_t paramCount, ustr_t actionName, ref_t actionRef,
   ref_t flags, ref_t* signature, size_t signatureLen,
   bool withoutWeakMessages, bool noSignature)
{
   if ((flags & PREFIX_MESSAGE_MASK) == VARIADIC_MESSAGE) {
      paramCount = 1;
      // HOTFIX : extension is a special case - target should be included as well for variadic function
      if (scope.isExtension && test(flags, FUNCTION_MESSAGE))
         paramCount++;
   }

   // NOTE : a message target should be included as well for a normal message
   pos_t argCount = test(flags, FUNCTION_MESSAGE) ? 0 : 1;
   argCount += paramCount;

   if (actionRef != 0) {
      // HOTFIX : if the action was already resolved - do nothing
   }
   else if (actionName.length() > 0) {
      ref_t signatureRef = 0;
      if (signatureLen > 0)
         signatureRef = scope.moduleScope->module->mapSignature(signature, signatureLen, false);

      actionRef = scope.moduleScope->module->mapAction(actionName, signatureRef, false);

      if (withoutWeakMessages && noSignature && test(scope.getClassFlags(false), elClosed)) {
         // HOTFIX : for the nested closed class - special handling is requiered
         ClassScope* classScope = Scope::getScope<ClassScope>(scope, Scope::ScopeLevel::Class);
         if (!classScope->info.methods.exist(encodeMessage(actionRef, argCount, flags))) {
            actionRef = scope.moduleScope->module->mapAction(actionName, 0, false);
         }
      }
   }
   else return 0;

   return encodeMessage(actionRef, argCount, flags);
}

ref_t Compiler::retrieveTemplate(NamespaceScope& scope, SyntaxNode node, List<SyntaxNode>& parameters,
   ustr_t prefix, SyntaxKey argKey, ustr_t postFix)
{
   SyntaxNode identNode = node.firstChild(SyntaxKey::TerminalMask); // can be inserted as a virtual terminal to be used in error reporting

   IdentifierString templateName;

   if (argKey != SyntaxKey::None) {
      SyntaxNode current = node.firstChild();
      while (current.key != SyntaxKey::None) {
         if (current.key == argKey) {
            // !! refactoring needed
            if (argKey == SyntaxKey::Expression) {
               parameters.add(current.firstChild());
            }
            else parameters.add(current);
         }

         current = current.nextNode();
      }
   }

   templateName.append(prefix);
   templateName.append(identNode.identifier());
   templateName.append('#');
   templateName.appendInt(parameters.count());
   if (!postFix.empty())
      templateName.append(postFix);

   NamespaceScope* ns = &scope;
   ref_t reference = ns->resolveImplicitIdentifier(*templateName, false, true);
   while (!reference && ns->parent != nullptr) {
      ns = Scope::getScope<NamespaceScope>(*ns->parent, Scope::ScopeLevel::Namespace);
      if (ns) {
         reference = ns->resolveImplicitIdentifier(*templateName, false, false);
      }
      else break;
   }

   return reference;
}

ref_t Compiler::retrieveBlock(NamespaceScope& scope, SyntaxNode node)
{
   SyntaxNode identNode = node.firstChild(SyntaxKey::TerminalMask);

   IdentifierString templateName;

   templateName.append(CLASSBLOCK_PREFIX);
   templateName.append(identNode.identifier());

   NamespaceScope* ns = &scope;
   ref_t reference = ns->resolveImplicitIdentifier(*templateName, false, true);
   while (!reference && ns->parent != nullptr) {
      ns = Scope::getScope<NamespaceScope>(*ns->parent, Scope::ScopeLevel::Namespace);
      if (ns) {
         reference = ns->resolveImplicitIdentifier(*templateName, false, false);
      }
      else break;
   }

   return reference;
}

bool Compiler :: importParameterizedTemplate(Scope& scope, SyntaxNode node, SyntaxNode target)
{
   TypeAttributes attributes = {};

   TemplateTypeList typeList;
   declareTemplateAttributes(scope, node, typeList, attributes, true, false);
   if (attributes.isNonempty())
      scope.raiseError(errInvalidOperation, node);

   // HOTFIX : generate a temporal template to pass the type
   SyntaxTree dummyTree;
   List<SyntaxNode> parameters({});
   declareTemplateParameters(scope.module, typeList, dummyTree, parameters);

   SyntaxTree dummyTree2;
   List<SyntaxNode> arguments({});
   declareArguments(node, dummyTree, arguments);

   NamespaceScope* ns = Scope::getScope<NamespaceScope>(scope, Scope::ScopeLevel::Namespace);

   // try resolve as a normal parameterized template
   IdentifierString paramPostfix("##");
   paramPostfix.appendInt(arguments.count_int());
   ref_t templateRef = retrieveTemplate(*ns, node, parameters, nullptr, SyntaxKey::None, paramPostfix.str());

   if (!templateRef) {
      // try resolve as a variadic parameterized template
      paramPostfix.truncate(2);
      paramPostfix.append("1#");

      templateRef = retrieveTemplate(*ns, node, parameters, nullptr, SyntaxKey::None, paramPostfix.str());
   }   

   if (!templateRef)
      return false;

   if (!_templateProcessor->importParameterizedTemplate(*scope.moduleScope, templateRef, target, parameters, arguments))
      scope.raiseError(errInvalidOperation, node);

   return true;
}

static inline void copyTemplateTypes(SyntaxNode node, SyntaxNode target)
{
   SyntaxNode current = node.firstChild();
   while (current != SyntaxKey::None) {
      switch (current.key) {
         case SyntaxKey::Type:
         case SyntaxKey::TemplateArg:
            copyTemplateTypes(current, target);
            break;
         case SyntaxKey::TemplateType:
         {
            SyntaxNode typeNode = target.insertNode(SyntaxKey::TemplateType);
            SyntaxTreeWriter writer(typeNode);
            SyntaxTree::copyNodeSafe(writer, current);
            break;
         }
         default:
            break;
      }

      current = current.nextNode();
   }
}

bool Compiler::importTemplate(Scope& scope, SyntaxNode node, SyntaxNode target, bool weakOne)
{
   TypeAttributes attributes = {};

   TemplateTypeList typeList;
   declareTemplateAttributes(scope, node, typeList, attributes, true, false);
   if (attributes.isNonempty())
      scope.raiseError(errInvalidOperation, node);

   // HOTFIX : let's copy template types to be resolved in compile pass;
   //          the proper solution would be probably to inject template type as is
   copyTemplateTypes(node, target);

   // HOTFIX : generate a temporal template to pass the type
   SyntaxTree dummyTree;
   List<SyntaxNode> parameters({});
   declareTemplateParameters(scope.module, typeList, dummyTree, parameters);

   NamespaceScope* ns = Scope::getScope<NamespaceScope>(scope, Scope::ScopeLevel::Namespace);
   ref_t templateRef = retrieveTemplate(*ns, node, parameters, nullptr, SyntaxKey::None, weakOne ? WEAK_POSTFIX : nullptr);
   if (!templateRef)
      return false;

   if (!_templateProcessor->importTemplate(*scope.moduleScope, templateRef, target, node, parameters))
      scope.raiseError(errInvalidOperation, node);

   return true;
}

bool Compiler::includeBlock(Scope& scope, SyntaxNode node, SyntaxNode target)
{
   bool textBlock = false;
   declareIncludeAttributes(scope, node, textBlock);
   if (!textBlock)
      scope.raiseError(errInvalidOperation, node);

   NamespaceScope* ns = Scope::getScope<NamespaceScope>(scope, Scope::ScopeLevel::Namespace);
   ref_t templateRef = retrieveBlock(*ns, node);
   if (!templateRef)
      return false;

   if (!_templateProcessor->importTextblock(*scope.moduleScope, templateRef, target))
      scope.raiseError(errInvalidOperation, node);

   return true;
}

bool Compiler::importInlineTemplate(Scope& scope, SyntaxNode node, ustr_t postfix, SyntaxNode target)
{
   List<SyntaxNode> parameters({});

   NamespaceScope* ns = Scope::getScope<NamespaceScope>(scope, Scope::ScopeLevel::Namespace);
   ref_t templateRef = retrieveTemplate(*ns, node, parameters, postfix, SyntaxKey::Expression, nullptr);
   if (!templateRef)
      return false;

   if (!_templateProcessor->importInlineTemplate(*scope.moduleScope, templateRef, target, parameters))
      scope.raiseError(errInvalidOperation, node);

   return true;
}

bool Compiler :: importMemberTemplate(Scope& scope, SyntaxNode node, ustr_t postfix, SyntaxNode& target)
{
   bool propertyOne = target == SyntaxKey::Field;

   List<SyntaxNode> parameters({});

   SyntaxTree tree;
   SyntaxTreeWriter writer(tree);
   writer.newNode(SyntaxKey::Root);
   // add implicit name
   SyntaxNode nameNode = target.findChild(SyntaxKey::Name);
   if (nameNode != SyntaxKey::None) {
      writer.newNode(SyntaxKey::TemplateArg);
      SyntaxTree::copyNode(writer, nameNode, true);

      parameters.add(writer.CurrentNode());

      writer.closeNode();
   }
   else return false; // NOTE : the declaration must contain at least a name

   // add implicit type
   SyntaxNode typeNode = target.findChild(SyntaxKey::Type, SyntaxKey::TemplateType, SyntaxKey::NullableType, SyntaxKey::ArrayType);
   if (typeNode != SyntaxKey::None) {
      writer.newNode(SyntaxKey::TemplateArg);
      SyntaxTree::copyNode(writer, typeNode, true);

      parameters.add(writer.CurrentNode());

      writer.closeNode();
   }

   // add extra arguments if available
   SyntaxNode extraNameNode = node.findChild(SyntaxKey::Expression);
   if (propertyOne && extraNameNode != SyntaxKey::None) {
      if (!isSimpleNode(extraNameNode))
         return false;

      // the third one is a name as well - only for the property template
      writer.newNode(SyntaxKey::TemplateArg);
      writer.newNode(SyntaxKey::Name);
      SyntaxTree::copyNode(writer, extraNameNode.firstChild(), false);

      writer.closeNode();
      parameters.add(writer.CurrentNode());

      writer.closeNode();

      // only upto three arguments are allowed so far
      if (extraNameNode.nextNode() != SyntaxKey::None)
         scope.raiseError(errInvalidSyntax, extraNameNode.nextNode());
   }

   writer.closeNode();

   NamespaceScope* ns = Scope::getScope<NamespaceScope>(scope, Scope::ScopeLevel::Namespace);
   ref_t templateRef = retrieveTemplate(*ns, node, parameters, postfix, SyntaxKey::TemplateArg, nullptr);
   if (!templateRef)
      return false;

   // NOTE : for the property template, target is the property field
   if (!_templateProcessor->importMemberTemplate(*scope.moduleScope, templateRef,
      target, propertyOne, parameters))
   {
      scope.raiseError(errInvalidOperation, node);
   }
   // field must be declared explictitly inside the field template;
   // so the original field must be removed
   target.setKey(SyntaxKey::Idle);

   // try to find a new field and set it as a target
   SyntaxNode newTarget = SyntaxTree::gotoNode(target, propertyOne ? SyntaxKey::Field : SyntaxKey::Method);
   if (newTarget == SyntaxKey::Field)
      target = newTarget;

   return true;
}

ustr_t Compiler :: retrieveDictionaryOwner(Scope& scope, ustr_t properName, ustr_t defaultPrefix, ExpressionAttribute mode)
{
   if (EAttrs::test(mode, EAttr::StrongResolved))
      return defaultPrefix;

   NamespaceScope* nsScope = Scope::getScope<NamespaceScope>(scope, Scope::ScopeLevel::Namespace);
   for (auto it = nsScope->importedNs.start(); !it.eof(); ++it) {
      IdentifierString fullName(META_PREFIX, *it, "@", properName);
      fullName.replaceAll('\'', '@', 0);

      ref_t reference = scope.moduleScope->resolveImportedIdentifier(*fullName, &nsScope->importedNs);
      if (reference)
         return *it;
   }

   if (nsScope->parent) {
      return retrieveDictionaryOwner(*nsScope->parent, properName, defaultPrefix, mode);
   }

   return defaultPrefix;
}

bool Compiler :: declareImport(Scope& scope, SyntaxNode node)
{
   MetaScope metaScope(&scope, Scope::ScopeLevel::Namespace);

   SyntaxNode objNode = node.firstChild();
   SyntaxNode exprNode = objNode.nextNode();

   ObjectInfo alias = evalExpression(metaScope, objNode);
   ObjectInfo externalName = evalExpression(metaScope, exprNode);

   if (alias.kind == ObjectKind::ExternLibrary && externalName.kind == ObjectKind::StringLiteral) {
      scope.moduleScope->declareImport(
         scope.module->resolveConstant(alias.reference),
         scope.module->resolveConstant(externalName.reference)
      );

      return true;
   }

   return false;
}

void Compiler :: declareDictionary(Scope& scope, SyntaxNode node, Visibility visibility, Scope::ScopeLevel level, bool shareMode)
{
   bool superMode = false;
   TypeInfo typeInfo = { V_DICTIONARY, V_INT32 };
   declareDictionaryAttributes(scope, node, typeInfo, superMode);

   if (superMode) {
      switch (level) {
         case Scope::ScopeLevel::Class:
         case Scope::ScopeLevel::Symbol:
            level = Scope::ScopeLevel::Namespace;
            break;
         case Scope::ScopeLevel::Method:
         case Scope::ScopeLevel::Field:
            level = Scope::ScopeLevel::Class;
            break;
         default:
            break;
      }
   }

   SyntaxNode name = node.findChild(SyntaxKey::Name);

   IdentifierString prefix(META_PREFIX);
   ustr_t ident = name.firstChild(SyntaxKey::TerminalMask).identifier();
   if (shareMode) {
      prefix.append(retrieveDictionaryOwner(scope, ident, scope.module->name(), EAttr::None));
   }
   else prefix.append(scope.module->name());

   prefix.replaceAll('\'', '@', 0);
   prefix.append('@');

   IdentifierString postfix;
   switch (level) {
      case Scope::ScopeLevel::Class:
      {
         ClassScope* classScope = Scope::getScope<ClassScope>(scope, Scope::ScopeLevel::Class);
         postfix.append('$');
         postfix.append(scope.module->resolveReference(classScope->reference));

         break;
      }
      default:
         break;
   }

   postfix.replaceAll('\'', '@', 0);

   ref_t reference = mapNewTerminal(scope, *prefix, name, *postfix, visibility, true);
   ref_t mask = resolveDictionaryMask(typeInfo);

   assert(mask != 0);

   // create a meta section
   scope.moduleScope->module->mapSection(reference | mask, false);

   // NOTE : comment it to prevent from executing second time
   node.setKey(SyntaxKey::Idle);
}

void Compiler :: declareSubExtensionTemplate(ClassScope& ownerScope, SyntaxNode node)
{
   ReferenceProperName prefix(ownerScope.module->resolveReference(ownerScope.reference));
   prefix.append(":");

   TemplateScope templateScope(&ownerScope, 0, Visibility::Private, _withDebugInfo);
   templateScope.nestedMode = true;
   templateScope.nestedPrefix = *prefix;
   declareTemplateClass(templateScope, node);

}

void Compiler :: declareSubClass(ClassScope& ownerScope, SyntaxNode node)
{
   ReferenceProperName prefix(ownerScope.module->resolveReference(ownerScope.reference));
   prefix.append(":");

   // set a sub class reference; by default it is a private
   Class classHelper(this, &ownerScope, 0, Visibility::Private, _withDebugInfo);
   classHelper.nestedMode = true;

   ref_t flags = classHelper.scope.info.header.flags;
   bool externalOp = false;
   bool extenion = isExtensionDeclaration(node);
   declareClassAttributes(classHelper.scope, node, flags, externalOp);

   if (!extenion && (classHelper.scope.visibility != Visibility::Private || externalOp))
      ownerScope.raiseError(errInvalidOperation, node);

   SyntaxNode name = node.findChild(SyntaxKey::Name);
   classHelper.scope.reference = mapNewTerminal(classHelper.scope, *prefix,
      name, nullptr, classHelper.scope.visibility);

   classHelper.scope.module->mapSection(classHelper.scope.reference | mskSymbolRef, false);

   node.setArgumentReference(classHelper.scope.reference);

   classHelper.declare(node);

   if (!extenion) {
      SyntaxNode nestedNode = node.parentNode().insertNode(SyntaxKey::NestedNamedClass, name.firstChild(SyntaxKey::TerminalMask).identifier());
      nestedNode.appendChild(SyntaxKey::Target, classHelper.scope.reference);
   }
}

void Compiler :: declareVMT(ClassScope& scope, SyntaxNode node, bool& withConstructors, bool& withDefaultConstructor,
   bool yieldMethodNotAllowed, bool staticNotAllowed, bool templateBased)
{
   SyntaxNode current = node.firstChild();
   while (current != SyntaxKey::None) {
      switch (current.key) {
         case SyntaxKey::Class:
            declareSubClass(scope, current);
            break;
         case SyntaxKey::ExtensionTemplate:
            declareSubExtensionTemplate(scope, current);
            break;
         case SyntaxKey::MetaExpression:
         {
            MetaScope metaScope(&scope, Scope::ScopeLevel::Class);

            evalStatement(metaScope, current);
            break;
         }
         case SyntaxKey::MetaDictionary:
            declareDictionary(scope, current, Visibility::Public, Scope::ScopeLevel::Class, false);
            break;
         case SyntaxKey::SharedMetaDictionary:
            declareDictionary(scope, current, Visibility::Public, Scope::ScopeLevel::Class, true);
            break;
         case SyntaxKey::ElseIfCondStatement:
         case SyntaxKey::CondStatement:
            if (!evalCondStatement(scope, current)) {
               skipCondStatement(current);
               continue;
            }
            break;
         case SyntaxKey::ElseCondStatement:
            skipCondStatement(current);
            break;
         case SyntaxKey::Method:
            if (SyntaxTree::ifChildExists(current, SyntaxKey::Attribute, V_EXTENSION)) {
               // COMPILER MAGIC : if the extension method is declared - inject nested extension
               SyntaxNode extNode = current;
               current = current.prevNode();
               if (extNode.existChild(SyntaxKey::MethodArgBlock)) {
                  injectNestedTemplateExtension(extNode);
               }
               else injectNestedExtension(extNode);
               if (current == SyntaxKey::None) {
                  // if it was the first element - start again
                  current = current.firstChild();
                  continue;
               }               
            }
            else {
               MethodScope methodScope(&scope);
               methodScope.isExtension = scope.extensionClassRef != 0;
               declareMethodAttributes(methodScope, current, methodScope.isExtension);

               if (!current.arg.reference) {
                  // NOTE : an extension method must be strong-resolved
                  declareVMTMessage(methodScope, current,
                     methodScope.checkHint(MethodHint::Extension), true, templateBased);

                  current.setArgumentReference(methodScope.message);
               }
               else {
                  methodScope.message = current.arg.reference;
                  if (current.existChild(SyntaxKey::NillableInfo))
                     methodScope.info.nillableArgs = current.findChild(SyntaxKey::NillableInfo).arg.value;
               }

               declareMethodMetaInfo(methodScope, current);
               declareMethod(methodScope, current, scope.abstractMode, staticNotAllowed, yieldMethodNotAllowed);

               if (methodScope.checkHint(MethodHint::Constructor)) {
                  withConstructors = true;
                  if ((methodScope.message & ~STATIC_MESSAGE) == scope.moduleScope->buildins.constructor_message) {
                     withDefaultConstructor = true;
                  }
                  else if (getArgCount(methodScope.message) == 0 && (MethodInfo::checkVisibility(methodScope.info, MethodHint::Protected)
                     || MethodInfo::checkVisibility(methodScope.info, MethodHint::Internal)))
                  {
                     // check if it is protected / iternal default constructor
                     ref_t dummy = 0;
                     ustr_t actionName = scope.module->resolveAction(getAction(methodScope.message), dummy);
                     if (actionName.endsWith(CONSTRUCTOR_MESSAGE2) || actionName.endsWith(CONSTRUCTOR_MESSAGE))
                        withDefaultConstructor = true;
                  }
               }
               else if (methodScope.checkHint(MethodHint::Predefined)) {
                  auto info = scope.info.methods.get(methodScope.message);
                  if (methodScope.checkHint(MethodHint::Indexed)) {
                     // predefined method cannot be indexed
                     if (_verbose) {
                        IdentifierString messageName;
                        ByteCodeUtil::resolveMessageName(messageName, scope.module, methodScope.message);

                        _errorProcessor->info(infoPredefinedIndexedMethod, *messageName);
                     }

                     scope.raiseError(errIllegalMethod, current);
                  }
                  else if (!info.hints) {
                     // HOTFIX : the predefined method info should be saved separately
                     scope.info.methods.add(methodScope.message, methodScope.info);
                  }
                  else scope.raiseError(errIllegalMethod, current);
               }

               if (!_logic->validateMessage(*scope.moduleScope, methodScope.info.hints, methodScope.message)) {
                  scope.raiseError(errIllegalMethod, current);
               }
            }
            break;
         default:
            break;
      }

      current = current.nextNode();
   }
}

Compiler::InheritResult Compiler :: inheritClass(ClassScope& scope, ref_t parentRef, bool ignoreSealed)
{
   ref_t flagCopy = scope.info.header.flags;
   ref_t classClassCopy = scope.info.header.classRef;

   auto parentInfo = scope.moduleScope->getModule(scope.moduleScope->resolveFullName(parentRef), true);
   if (parentInfo.unassigned())
      return InheritResult::irUnsuccessfull;

   MemoryBase* metaData = parentInfo.module->mapSection(parentInfo.reference | mskMetaClassInfoRef, true);
   if (metaData == nullptr)
      return InheritResult::irUnsuccessfull;

   MemoryReader reader(metaData);
   if (scope.moduleScope->module != parentInfo.module) {
      ClassInfo copy;
      copy.load(&reader);

      CompilerLogic::importClassInfo(copy, scope.info, parentInfo.module, scope.module, false, true);
   }
   else {
      scope.info.load(&reader, false);

      // mark all methods as inherited
      auto it = scope.info.methods.start();
      while (!it.eof()) {
         mssg_t message = it.key();
         MethodInfo mi = *it;

         (*it).inherited = true;
         ++it;

         // private methods are not inherited
         if (MethodInfo::checkVisibility(mi, MethodHint::Private)) {
            scope.info.methods.exclude(message);
         }
      }
   }

   if (!ignoreSealed && test(scope.info.header.flags, elFinal)) {
      // COMPILER MAGIC : if it is a unsealed nested class inheriting its owner
      if (!test(scope.info.header.flags, elSealed) && test(flagCopy, elNestedClass)) {
         ClassScope* owner = Scope::getScope<ClassScope>(scope, Scope::ScopeLevel::OwnerClass);
         if (test(owner->info.header.flags, elClassClass) && scope.info.header.classRef == owner->reference) {
            // HOTFIX : if it is owner class class - allow it as well
         }
         else if (owner->reference != parentRef) {
            return InheritResult::irSealed;
         }
      }
      else return InheritResult::irSealed;
   }

   // cache the class class reference
   if (!scope.moduleScope->cachedClassReferences.exist(parentRef))
      scope.moduleScope->cachedClassReferences.add(parentRef, scope.info.header.classRef);

   // restore parent and flags
   scope.info.header.parentRef = parentRef;
   scope.info.header.classRef = classClassCopy;

   scope.info.header.flags |= flagCopy;
   scope.info.inheritLevel++;

   return InheritResult::irSuccessfull;
}

void Compiler::checkMethodDuplicates(ClassScope& scope, SyntaxNode node, mssg_t message,
   mssg_t publicMessage, bool protectedOne, bool internalOne)
{
   if (!test(message, STATIC_MESSAGE) && scope.info.methods.exist(publicMessage | STATIC_MESSAGE)) {
      // there should be no public method with the same name
      scope.raiseError(errDupPrivateMethod, node);
   }
   if (publicMessage != message && scope.info.methods.exist(publicMessage)) {
      // there should be no public method with the same name
      scope.raiseError(errDupPublicMethod, node);
   }
   if (!protectedOne && scope.getMssgAttribute(publicMessage, ClassAttribute::ProtectedAlias)) {
      // there should be no protected method with the same name
      scope.raiseError(errDupProtectedMethod, node);
   }
   if (!internalOne && scope.getMssgAttribute(publicMessage, ClassAttribute::InternalAlias)) {
      // there should be no internal method with the same name
      scope.raiseError(errDupInternalMethod, node);
   }
}

inline static void saveConstInfo(ModuleBase* module, ref_t constRef, ref_t typeRef)
{
   SymbolInfo constantInfo = { SymbolType::Constant, constRef, typeRef, false };
   MemoryWriter metaWriter(module->mapSection(constRef | mskMetaSymbolInfoRef, false), 0);
   assert(metaWriter.length() == 0);
   constantInfo.save(&metaWriter);
}

ref_t Compiler::generateConstant(Scope& scope, ObjectInfo& retVal, ref_t constRef, bool saveScope)
{
   // check if the constant can be resolved immediately
   switch (retVal.kind) {
      case ObjectKind::Singleton:
         return retVal.reference;
      case ObjectKind::Constant:
      case ObjectKind::ConstArray:
         if (saveScope) {
            saveConstInfo(scope.module, retVal.reference, retVal.typeInfo.typeRef);
         }
         return retVal.reference;
      case ObjectKind::StringLiteral:
      case ObjectKind::WideStringLiteral:
      case ObjectKind::IntLiteral:
      case ObjectKind::LongLiteral:
      case ObjectKind::Float64Literal:
         break;
      default:
         return 0;
   }

   // otherwise we have to create the constant
   ModuleBase* module = scope.module;
   if (!constRef)
      constRef = scope.moduleScope->mapAnonymous("const");

   NamespaceScope* nsScope = Scope::getScope<NamespaceScope>(scope, Scope::ScopeLevel::Namespace);
   MemoryWriter dataWriter(module->mapSection(constRef | mskConstant, false));
   switch (retVal.kind) {
      case ObjectKind::StringLiteral:
      {
         ustr_t value = module->resolveConstant(retVal.reference);
         if (emptystr(value)) {
            dataWriter.writeChar(0);
         }
         else dataWriter.writeString(value, value.length_pos() + 1);

         retVal.typeInfo = { scope.moduleScope->buildins.literalReference };
         break;
      }
      case ObjectKind::WideStringLiteral:
      {
         ustr_t value = module->resolveConstant(retVal.reference);
         if (!emptystr(value)) {
            WideMessage wideValue(value);

            dataWriter.writeWideString(*wideValue, wideValue.length_pos() + 1);
         }
         else dataWriter.writeWord(0);

         retVal.typeInfo = { scope.moduleScope->buildins.wideReference };
         break;
      }
      case ObjectKind::IntLiteral:
      {
         nsScope->defineIntConstant(constRef, retVal.extra);

         dataWriter.writeDWord(retVal.extra);

         retVal.typeInfo = { scope.moduleScope->buildins.intReference };
         break;
      }
      case ObjectKind::Float64Literal:
      {
         ustr_t valueStr = module->resolveConstant(retVal.reference);
         double value = StrConvertor::toDouble(valueStr);

         dataWriter.write(&value, sizeof(double));

         retVal.typeInfo = { scope.moduleScope->buildins.realReference };
         break;
      }
      case ObjectKind::Float32Literal:
      {
         ustr_t valueStr = module->resolveConstant(retVal.reference);
         double value = StrConvertor::toFloat(valueStr);

         dataWriter.write(&value, sizeof(double));

         retVal.typeInfo = { scope.moduleScope->buildins.floatReference };
         break;
      }
      case ObjectKind::LongLiteral:
      {
         ustr_t valueStr = module->resolveConstant(retVal.reference);
         long long value = StrConvertor::toLong(valueStr, 16);

         dataWriter.write(&value, sizeof(double));

         retVal.typeInfo = { scope.moduleScope->buildins.longReference };
         break;
      }
      default:
         break;
   }

   ref_t typeRef = resolveStrongType(scope, retVal.typeInfo);
   if (!typeRef)
      return 0;

   dataWriter.Memory()->addReference(typeRef | mskVMTRef, (pos_t)-4);

   // save constant meta info
   if (saveScope) {
      saveConstInfo(module, constRef, typeRef);
   }

   return constRef;
}

static inline TypeInfo retrieveTypeInfo(SyntaxNode node)
{
   if (node == SyntaxKey::None)
      return {};

   ref_t reference = node.findChild(SyntaxKey::Target).arg.reference;
   ref_t attributes = node.findChild(SyntaxKey::Attribute).arg.reference;

   return { reference, 0, attributes == V_NILLABLE };
}

mssg_t Compiler :: overwriteAsAsyncFunction(Scope& scope, mssg_t weakMessage)
{
   pos_t argCount = 0;
   ref_t dummyRef, flags = 0;
   decodeMessage(weakMessage, dummyRef, argCount, flags);
   ref_t signRef = 0;
   scope.module->resolveAction(dummyRef, signRef);

   ref_t actionRef = scope.module->mapAction(ASYNC_INVOKE_MESSAGE, signRef, false);

   return encodeMessage(actionRef, argCount, flags);
}

void Compiler::addTypeInfo(Scope& scope, SyntaxNode node, SyntaxKey key, TypeInfo typeInfo)
{
   SyntaxNode info = node.appendChild(key);
   info.appendChild(SyntaxKey::Target, resolveStrongType(scope, typeInfo.typeRef, true));
   if (typeInfo.nillable)
      info.appendChild(SyntaxKey::Attribute, V_NILLABLE);
}

void Compiler :: generateMethodAttributes(ClassScope& scope, SyntaxNode node,
   MethodInfo& methodInfo, bool abstractBased)
{
   mssg_t message = node.arg.reference;

   if (abstractBased || scope.abstractMode) {
      methodInfo.hints &= ~((ref_t)MethodHint::Abstract);
   }

   methodInfo.hints |= node.findChild(SyntaxKey::Hints).arg.reference;
   methodInfo.extra_hints |= node.findChild(SyntaxKey::ExtraHints).arg.reference;

   if (node.existChild(SyntaxKey::Autogenerated)) {
      methodInfo.hints |= (ref_t)MethodHint::Autogenerated;
   }
   else methodInfo.hints &= ~((ref_t)MethodHint::Autogenerated);

   // add a stacksafe attribute for the embeddable structure automatically, except multi-methods
   if (_logic->isEmbeddableStruct(scope.info.header.flags) && !MethodScope::checkHint(methodInfo, MethodHint::Multimethod))
      methodInfo.hints |= (ref_t)MethodHint::Stacksafe;

   TypeInfo outputInfo = retrieveTypeInfo(node.findChild(SyntaxKey::OutputInfo));

   mssg_t multiMethod = node.findChild(SyntaxKey::Multimethod).arg.reference;
   if (multiMethod)
      methodInfo.multiMethod = multiMethod;

   mssg_t byRefMethod = node.findChild(SyntaxKey::ByRefRetMethod).arg.reference;
   if (byRefMethod)
      methodInfo.byRefHandler = byRefMethod;

   int nodeNillableArgs = node.findChild(SyntaxKey::NillableInfo).arg.value;
   // validate if the nullable signatures matche each other
   if (methodInfo.nillableArgs != 0 && methodInfo.nillableArgs != nodeNillableArgs) {
      scope.raiseWarning(WARNING_LEVEL_1, wrnNillableRedefined, node);
   }

   methodInfo.nillableArgs = nodeNillableArgs;

   // check duplicates with different visibility scope
   if (MethodInfo::checkVisibility(methodInfo, MethodHint::Private)) {
      checkMethodDuplicates(scope, node, message, message & ~STATIC_MESSAGE, false, false);
   }
   else if (MethodInfo::checkVisibility(methodInfo, MethodHint::Protected, MethodHint::Internal)) {
      // if it is internal / protected message save the public alias
      ref_t signRef = 0;
      ustr_t name = scope.module->resolveAction(getAction(message), signRef);
      mssg_t publicMessage = 0;

      if (name.compare(CONSTRUCTOR_MESSAGE2)) {
         publicMessage = overwriteArgCount(scope.moduleScope->buildins.constructor_message, getArgCount(message));
      }
      else {
         size_t index = name.findStr("$$");
         if (index == NOTFOUND_POS)
            scope.raiseError(errDupInternalMethod, node);

         publicMessage = overwriteAction(message, scope.module->mapAction(name + index + 2, signRef, false));
         publicMessage &= ~STATIC_MESSAGE;
      }

      if (MethodInfo::checkVisibility(methodInfo, MethodHint::Protected)) {
         checkMethodDuplicates(scope, node, message, publicMessage, true, false);

         scope.addMssgAttribute(publicMessage, ClassAttribute::ProtectedAlias, message);
      }
      else {
         checkMethodDuplicates(scope, node, message, publicMessage, false, true);

         scope.addMssgAttribute(publicMessage, ClassAttribute::InternalAlias, message);
      }
   }
   else {
      checkMethodDuplicates(scope, node, message, message, false, false);
   }

   if (!outputInfo.typeRef) {
      if (methodInfo.outputRef && !node.existChild(SyntaxKey::Autogenerated)
         && !test(methodInfo.hints, (ref_t)MethodHint::Constructor)
         && message != scope.moduleScope->buildins.constructor_message)
      {
         //warn if the method output was not redeclared, ignore auto generated methods
         //!!hotfix : ignore the warning for the constructor
         scope.raiseWarning(WARNING_LEVEL_1, wrnTypeInherited, node);
      }
   }
   else {
      ref_t outputRef = resolveStrongType(scope, outputInfo, true);
      if (methodInfo.outputRef && methodInfo.outputRef != outputRef) {
         if (_verbose) {
            ustr_t expectedReference = scope.module->resolveReference(methodInfo.outputRef);
            ustr_t actualReference = scope.module->resolveReference(outputRef);

            _errorProcessor->info(infoExptectedType, expectedReference, actualReference);
         }

         scope.raiseError(errTypeAlreadyDeclared, node);
      }
      if ((outputRef && methodInfo.outputRef && MethodInfo::checkHint(methodInfo, MethodHint::Nillable) != outputInfo.nillable)) {
         scope.raiseWarning(WARNING_LEVEL_1, wrnNillableOutputRedefined, node);
      }

      methodInfo.outputRef = outputRef;
      methodInfo.hints |= outputInfo.nillable ? (ref_t)MethodHint::Nillable : 0;
   }

   if (isOpenArg(message))
      scope.info.header.flags |= elWithVariadics;

   if (MethodScope::checkHint(methodInfo, MethodHint::Generic))
      scope.info.header.flags |= elWithGenerics;

   // adjust objects with custom dispatch handler
   if (message == scope.moduleScope->buildins.dispatch_message && scope.reference != scope.moduleScope->buildins.superReference) {
      scope.info.header.flags |= elWithCustomDispatcher;
   }
}

pos_t Compiler::saveMetaInfo(ModuleBase* module, ustr_t value, ustr_t postfix)
{
   IdentifierString sectionName(META_PREFIX, postfix);

   MemoryBase* section = module->mapSection(module->mapReference(*sectionName, false) | mskLiteralListRef, false);
   MemoryWriter writer(section);

   pos_t position = writer.position();
   writer.writeString(value);

   return position;
}

void Compiler::generateParamNameInfo(ClassScope& scope, SyntaxNode node, mssg_t message)
{
   ClassAttributeKey key = { message, ClassAttribute::ParameterName };

   while (scope.info.attributes.exist(key))
      scope.info.attributes.exclude(key);

   SyntaxNode current = node.firstChild();
   while (current != SyntaxKey::None) {
      if (current == SyntaxKey::Parameter) {
         ustr_t paramName = current.findChild(SyntaxKey::Name).firstChild(SyntaxKey::TerminalMask).identifier();

         scope.info.attributes.add(key, saveMetaInfo(scope.module, paramName, PARAMETER_NAMES));
      }

      current = current.nextNode();
   }
}

void Compiler :: generateMethodDeclaration(ClassScope& scope, SyntaxNode node, bool closed, bool hideDuplicate)
{
   mssg_t message = node.arg.reference;
   MethodInfo methodInfo = {};

   auto methodIt = scope.info.methods.getIt(message);
   bool existing = !methodIt.eof();
   if (existing)
      methodInfo = *methodIt;

   // check if there is no duplicate method
   if (existing && !methodInfo.inherited) {
      if (hideDuplicate) {
         node.setKey(SyntaxKey::Idle);
      }
      else scope.raiseError(errDuplicatedMethod, node);
   }
   else {
      generateMethodAttributes(scope, node, methodInfo, scope.abstractBasedMode);
      if (_withMethodParamInfo)
         generateParamNameInfo(scope, node, message);

      bool privateOne = MethodInfo::checkVisibility(methodInfo, MethodHint::Private) || MethodScope::checkHint(methodInfo, MethodHint::Initializer);
      bool internalOne = MethodInfo::checkVisibility(methodInfo, MethodHint::Internal);
      bool hiddenOne = internalOne && MethodScope::checkHint(methodInfo, MethodHint::Indexed);
      bool autoMultimethod = SyntaxTree::ifChildExists(node, SyntaxKey::Autogenerated, -1);
      bool predefined = MethodScope::checkHint(methodInfo, MethodHint::Predefined);

      // if the class is closed, no new methods can be declared
      // except private sealed ones (which are declared outside the class VMT)
      if (!existing && closed && !privateOne && !predefined && !hiddenOne) {
         IdentifierString messageName;
         ByteCodeUtil::resolveMessageName(messageName, scope.module, message);

         _errorProcessor->info(infoNewMethod, *messageName);

         scope.raiseError(errClosedParent, node);
      }

      // HOTFIX : auto generated sealed static methods should be allowed
      if (existing && MethodInfo::checkType(methodInfo, MethodHint::Sealed) && !autoMultimethod)
         scope.raiseError(errClosedMethod, node);

      if (test(scope.info.header.flags, elExtension) && (privateOne || internalOne))
         // private / internal methods cannot be declared in the extension
         scope.raiseError(errIllegalPrivate, node);

      // HOTFIX : ignore auto generated multi-methods
      if (test(scope.info.header.flags, elExtension) && !autoMultimethod)
         declareExtension(scope, message, scope.visibility != Visibility::Public);

      methodInfo.inherited = false;

      if (predefined)
         methodInfo.hints &= ~((ref_t)MethodHint::Predefined);

      if (!existing) {
         scope.info.methods.add(message, methodInfo);
      }
      else *methodIt = methodInfo;
   }
}

static inline mssg_t retrieveMethod(VirtualMethodList& implicitMultimethods, mssg_t multiMethod)
{
   return implicitMultimethods.retrieve<mssg_t>(multiMethod, [](mssg_t arg, VirtualMethod current)
      {
         return current.message == arg;
      }).message;
}

mssg_t Compiler::defineMultimethod(Scope& scope, mssg_t messageRef, bool extensionMode)
{
   pos_t argCount = 0;
   ref_t actionRef = 0, flags = 0, signRef = 0;
   decodeMessage(messageRef, actionRef, argCount, flags);

   if (argCount <= (test(flags, FUNCTION_MESSAGE) ? 0u : 1u))
      return 0;

   ustr_t actionStr = scope.module->resolveAction(actionRef, signRef);

   if ((flags & PREFIX_MESSAGE_MASK) == VARIADIC_MESSAGE) {
      // COMPILER MAGIC : for variadic message - use the most general message
      ref_t genericActionRef = scope.moduleScope->module->mapAction(actionStr, 0, false);

      pos_t genericArgCount = 2;
      // HOTFIX : a variadic extension is a special case of variadic function
      // - so the target should be included as well
      if (test(messageRef, FUNCTION_MESSAGE) && !extensionMode)
         genericArgCount = 1;

      mssg_t genericMessage = encodeMessage(genericActionRef, genericArgCount, flags);

      return genericMessage;
   }
   else if (signRef) {
      ref_t genericActionRef = scope.moduleScope->module->mapAction(actionStr, 0, false);
      mssg_t genericMessage = encodeMessage(genericActionRef, argCount, flags);

      return genericMessage;
   }

   return 0;
}

void Compiler::injectVirtualCode(SyntaxNode classNode, ClassScope& scope, bool interfaceBased)
{
   if (test(scope.info.header.flags, elClassClass)) {
      if (scope.info.attributes.exist({ 0, ClassAttribute::RuntimeLoadable })) {
         injectCastDispacher(scope, classNode, 
            scope.moduleScope->buildins.cast_dispatch_message,
            (static_cast<ClassClassScope*>(&scope))->getProperClassRef());
      }
   }
   else {
      if (!evalInitializers(scope, classNode)) {
         injectInitializer(classNode, SyntaxKey::Method, scope.moduleScope->buildins.init_message);
      }

      if (!test(scope.info.header.flags, elNestedClass) && !test(scope.info.header.flags, elRole)) {
         // skip class classes, extensions and singletons
         if (scope.reference != scope.moduleScope->buildins.superReference && !interfaceBased) {
            // auto generate cast$<type> message for explicitly declared classes
            ref_t reference = scope.reference;

            // HOTFIX : use weak template reference
            if (test(scope.info.header.flags, elTemplatebased))
               reference = mapAsWeakReference(scope.moduleScope, reference);

            ref_t signRef = scope.module->mapSignature(&reference, 1, false);
            ref_t actionRef = scope.module->mapAction(CAST_MESSAGE, signRef, false);

            injectVirtualReturningMethod(scope, classNode,
               encodeMessage(actionRef, 1, CONVERSION_MESSAGE),
               *scope.moduleScope->selfVar, reference);
         }
      }
   }
}

static inline TypeInfo mapOutputType(MethodInfo info)
{
   return { info.outputRef, 0, Compiler::MethodScope::checkHint(info, MethodHint::Nillable) };
}

void Compiler::injectVirtualMultimethod(SyntaxNode classNode, SyntaxKey methodType, Scope& scope,
   ref_t targetRef, ClassInfo& info, mssg_t multiMethod, int nillableArgs)
{
   MethodInfo methodInfo = {};

   auto m_it = info.methods.getIt(multiMethod);
   bool found = !m_it.eof();
   if (found)
      methodInfo = *m_it;

   if (!found || methodInfo.inherited) {
      Visibility visibility = Visibility::Public;
      if (MethodInfo::checkVisibility(methodInfo, MethodHint::Internal)) {
         visibility = Visibility::Internal;
      }
      else if (MethodInfo::checkVisibility(methodInfo, MethodHint::Protected)) {
         visibility = Visibility::Protected;
      }
      else if (MethodInfo::checkVisibility(methodInfo, MethodHint::Private)) {
         visibility = Visibility::Private;
      }

      bool inherited = methodInfo.inherited;
      // HOTFIX : predefined is not inherited one
      if (MethodScope::checkHint(methodInfo, MethodHint::Predefined))
         inherited = false;

      injectVirtualMultimethod(classNode, methodType, scope, targetRef, info, multiMethod, inherited,
         mapOutputType(methodInfo), visibility, nillableArgs);

      // COMPILER MAGIC : injecting try-multi-method dispather
      if (_logic->isTryDispatchAllowed(*scope.moduleScope, multiMethod)) {
         ref_t tryMessage = _logic->defineTryDispatcher(*scope.moduleScope/*, multiMethod*/);

         inherited = info.methods.exist(tryMessage);
         injectVirtualTryDispatch(classNode, methodType, info, tryMessage, multiMethod, inherited);
      }
   }
}

void Compiler :: injectVirtualMethods(SyntaxNode classNode, SyntaxKey methodType, Scope& scope,
   ref_t targetRef, ClassInfo& info, VirtualMethodList& implicitMultimethods)
{
   // generate implicit mutli methods
   for (auto it = implicitMultimethods.start(); !it.eof(); ++it) {
      decltype(auto) methodInfo = *it;
      switch (methodInfo.type) {
         case VirtualType::Multimethod:
            injectVirtualMultimethod(classNode, methodType, scope, targetRef, info, methodInfo.message, methodInfo.nillableArgs);
            break;
         default:
            break;
      }
   }
}

void Compiler :: declareVirtualMethods(/*SyntaxNode classNode, SyntaxKey methodType, Scope& scope,
   ref_t targetRef, */ClassInfo& info, VirtualMethodList& implicitMultimethods)
{
   // generate implicit mutli methods
   for (auto it = implicitMultimethods.start(); !it.eof(); ++it) {
      decltype(auto) methodInfo = *it;
      switch (methodInfo.type) {
         case VirtualType::ByRefHandler:
            declareByRefHandler(info, methodInfo.message, false);
            break;
         case VirtualType::AbstractByRefHandler:
            declareByRefHandler(info, methodInfo.message, true);
            break;
         case VirtualType::AsyncInvoker:
            declareAsyncInvoker(info, methodInfo.message);
            break;
         default:
            break;
      }
   }
}

void Compiler :: declareInvoker(ClassInfo& info, mssg_t targetMssg, MethodInfo& methodInfo, bool abstractOne, ref_t newHints)
{
   MethodInfo handlerInfo = {};
   auto m_it = info.methods.getIt(targetMssg);
   bool found = !m_it.eof();
   if (found)
      handlerInfo = *m_it;

   handlerInfo.hints |= newHints;

   handlerInfo.hints &= ~(ref_t)MethodHint::Mask;
   handlerInfo.hints |= (ref_t)MethodHint::Autogenerated;
   if (MethodInfo::checkVisibility(methodInfo, MethodHint::Private)) {
      handlerInfo.hints |= (ref_t)MethodHint::Private;
      handlerInfo.hints |= (ref_t)MethodHint::Sealed;
   }
   else {
      handlerInfo.hints |= (ref_t)MethodHint::Indexed;
      handlerInfo.hints |= test(info.header.flags, elSealed) ? (ref_t)MethodHint::Sealed : (ref_t)MethodHint::Normal;
      if (MethodInfo::checkVisibility(methodInfo, MethodHint::Protected)) {
         handlerInfo.hints |= (ref_t)MethodHint::Protected;
      }
      else if (MethodInfo::checkVisibility(methodInfo, MethodHint::Internal)) {
         handlerInfo.hints |= (ref_t)MethodHint::Internal;
      }
   }

   if (abstractOne) {
      handlerInfo.hints |= (ref_t)MethodHint::Abstract;
   }
   else handlerInfo.hints &= ~(ref_t)MethodHint::Abstract;

   handlerInfo.extra_hints |= (ref_t)MethodExtraHint::ByRefHandler;

   // HOTFIX : mark it as stacksafe if required
   if (_logic->isEmbeddableStruct(info.header.flags))
      handlerInfo.hints |= (ref_t)MethodHint::Stacksafe;

   if (found) {
      auto it = info.methods.getIt(targetMssg);
      (*it).hints = handlerInfo.hints;
   }
   else info.methods.add(targetMssg, handlerInfo);
}

void Compiler :: declareByRefHandler(ClassInfo& info, mssg_t message, bool abstractOne)
{
   MethodInfo methodInfo = info.methods.get(message);

   assert(methodInfo.byRefHandler != 0);

   declareInvoker(info, methodInfo.byRefHandler, methodInfo, abstractOne, 0);
}

void Compiler :: declareAsyncInvoker(ClassInfo& info, mssg_t asyncFunction)
{
   MethodInfo methodInfo = {};
   methodInfo.hints |= (ref_t)MethodHint::Async;

   declareInvoker(info, asyncFunction, methodInfo, false, (ref_t)MethodHint::Async);
}

mssg_t Compiler :: defineOutRefMethod(ClassScope& scope, mssg_t message, TypeInfo outputTypeInfo, bool isExtensionOrFunction)
{
   // NOTE : the embedable type should be read-only, otherwise it is possible that the changes will be lost
   if (outputTypeInfo.typeRef && _logic->isEmbeddableAndReadOnly(*scope.moduleScope, outputTypeInfo)) {
      ref_t actionRef, flags;
      pos_t argCount;
      decodeMessage(message, actionRef, argCount, flags);

      size_t argDiff = isExtensionOrFunction ? 0 : 1;

      ref_t signRef = 0;
      IdentifierString actionName(scope.module->resolveAction(actionRef, signRef));
      actionName.append(BYREF_POSTFIX);

      ref_t signArgs[ARG_COUNT];
      size_t signLen = scope.module->resolveSignature(signRef, signArgs);
      if (signLen == (size_t)argCount - argDiff) {
         signArgs[signLen++] = resolvePrimitiveType(*scope.moduleScope, { V_OUTWRAPPER, outputTypeInfo.typeRef }, true);

         mssg_t byRefMessage = encodeMessage(
            scope.module->mapAction(
               *actionName, scope.module->mapSignature(signArgs, signLen, false), false), argCount + 1, flags | STATIC_MESSAGE);

         return byRefMessage;
      }
   }

   return 0;
}

mssg_t Compiler :: defineOutRefMethod(ClassScope& scope, SyntaxNode node, bool isExtensionOrFunction)
{
   TypeInfo outputTypeInfo = retrieveTypeInfo(node.findChild(SyntaxKey::OutputInfo));

   return defineOutRefMethod(scope, node.arg.reference, outputTypeInfo, isExtensionOrFunction);
}

void Compiler::verifyMultimethods(Scope& scope, SyntaxNode node, SyntaxKey methodKey, ClassInfo& info, VirtualMethodList& implicitMultimethods)
{
   if (_logic->isNeedVerification(info, implicitMultimethods)) {
      SyntaxNode current = node.firstChild();
      while (current != SyntaxKey::None) {
         if (current == methodKey) {
            if (!_logic->verifyMultimethod(*scope.moduleScope, info, current.arg.reference)) {
               scope.raiseError(errNotCompatibleMulti, current.findChild(SyntaxKey::Name));
            }
         }
         current = current.nextNode();
      }
   }
}

void Compiler :: injectInplaceConstructors(ClassScope& classClassScope, ClassScope& classScope, SyntaxNode node)
{
   SyntaxNode current = node.firstChild();
   while (current != SyntaxKey::None) {
      if (current == SyntaxKey::Constructor) {
         bool dummy = false;
         if (getArgCount(current.arg.reference) < 2 && isDefaultOrConversionConstructor(classClassScope, current.arg.reference, false, dummy)
            && !current.firstChild(SyntaxKey::MemberMask).compare(SyntaxKey::RedirectDispatch, SyntaxKey::ReturnExpression))
         {
            MethodInfo constructorInfo = classClassScope.info.methods.get(current.arg.reference);

            declareInplaceConstructorHandler(current.arg.reference, constructorInfo, classScope, classClassScope);
         }
      }

      current = current.nextNode();
   }
}

void Compiler :: generateMethodDeclarations(ClassScope& scope, SyntaxNode node, SyntaxKey methodKey, bool closed)
{
   VirtualMethodList implicitMultimethods({});
   bool thirdPassRequired = false;

   // first pass - mark all multi-methods
   SyntaxNode current = node.firstChild();
   while (current != SyntaxKey::None) {
      if (current == methodKey) {
         ref_t hints = current.findChild(SyntaxKey::Hints).arg.reference;
         bool withRetOverload = test(hints, (ref_t)MethodHint::RetOverload);

         // HOTFIX : methods with ret overload are special case and should not be  part of the overload list
         mssg_t multiMethod = withRetOverload ? 0 : defineMultimethod(scope, current.arg.reference, scope.extensionClassRef != 0);
         if (multiMethod) {
            //COMPILER MAGIC : if explicit signature is declared - the compiler should contain the virtual multi method
            ref_t mmHints = (ref_t)MethodHint::Multimethod;
            if (SyntaxTree::ifChildExists(current, SyntaxKey::Attribute, V_INTERNAL))
               mmHints |= (ref_t)MethodHint::Internal;
            if (SyntaxTree::ifChildExists(current, SyntaxKey::Attribute, V_PROTECTED))
               mmHints |= (ref_t)MethodHint::Protected;
            if (SyntaxTree::ifChildExists(current, SyntaxKey::Attribute, V_STATIC))
               mmHints |= (ref_t)MethodHint::Static;
            if (SyntaxTree::ifChildExists(current, SyntaxKey::Attribute, V_PRIVATE))
               mmHints |= (ref_t)MethodHint::Private;
            if (SyntaxTree::ifChildExists(current, SyntaxKey::Attribute, V_INDEXED_ATTR))
               mmHints |= (ref_t)MethodHint::Indexed;

            // mark weak message as a multi-method
            auto m_it = scope.info.methods.getIt(multiMethod);
            if (!m_it.eof()) {
               (*m_it).hints |= mmHints;
            }
            else if (closed && !test(multiMethod, STATIC_MESSAGE)) {
               // do not declare a new method for the closed class except the private one
               current = current.nextNode();
               continue;
            }
            else {
               MethodInfo info = {};
               info.hints |= mmHints;
               info.hints |= (ref_t)MethodHint::Predefined;
               info.inherited = true;

               scope.info.methods.add(multiMethod, info);
            }

            current.appendChild(SyntaxKey::Multimethod, multiMethod);

            if (retrieveMethod(implicitMultimethods, multiMethod) == 0) {
               implicitMultimethods.add({ multiMethod, VirtualType::Multimethod, current.findChild(SyntaxKey::NillableInfo).arg.value });
               thirdPassRequired = true;
            }
         }

         if (methodKey != SyntaxKey::Constructor && !test(hints, (ref_t)MethodHint::Constant)) {
            // HOTFIX : do not generate byref handler for methods returning constant value & variadic method & yieldable
            if ((current.arg.reference & PREFIX_MESSAGE_MASK) != VARIADIC_MESSAGE && !SyntaxTree::ifChildExists(current, SyntaxKey::Attribute, V_YIELDABLE)) {
               mssg_t byRefMethod = withRetOverload ?
                  0 : defineOutRefMethod(scope, current, scope.extensionClassRef != 0
                     || SyntaxTree::ifChildExists(current, SyntaxKey::Attribute, V_FUNCTION));

               if (byRefMethod) {
                  // HOTFIX : ignore the redirect method
                  if (!current.existChild(SyntaxKey::Redirect) && retrieveMethod(implicitMultimethods, byRefMethod) == 0)
                  {
                     current.appendChild(SyntaxKey::ByRefRetMethod, byRefMethod);
                     if (SyntaxTree::ifChildExists(current, SyntaxKey::Attribute, V_ABSTRACT)) {
                        implicitMultimethods.add({ current.arg.reference, VirtualType::AbstractByRefHandler, 0 });
                     }
                     else implicitMultimethods.add({ current.arg.reference, VirtualType::ByRefHandler, 0 });
                  }
               }
            }
         }
         if (test(hints, (ref_t)MethodHint::Async) && test(current.arg.reference, FUNCTION_MESSAGE) 
            && current.findChild(SyntaxKey::Target).arg.reference == 0) 
         {
            // HOTFIX : temporally async extension must not be allowed
            if (test(scope.info.header.flags, elExtension))
               scope.raiseError(errIllegalMethod, current);

            // if it is an generic async function - generate invoker
            mssg_t invoker = overwriteAsAsyncFunction(scope, current.arg.reference);

            current.appendChild(SyntaxKey::AsyncInvoker, invoker);

            implicitMultimethods.add({ invoker, VirtualType::AsyncInvoker, 0 });

            // remove the initial async attribute
            SyntaxNode hintNode = current.findChild(SyntaxKey::Hints);
            if (hintNode != SyntaxKey::None) {
               hintNode.setArgumentReference(hintNode.arg.reference & ~(ref_t)MethodHint::Async);
            }

            //ref_t hints = current.findChild(SyntaxKey::Hints).arg.value;
         }

         if (_optMode) {
            defineOptMethodAttributes(scope, current);
         }
      }
      current = current.nextNode();
   }

   // second pass - ignore template based / autogenerated methods
   current = node.firstChild();
   while (current != SyntaxKey::None) {
      if (current == methodKey) {
         if (!current.existChild(SyntaxKey::Autogenerated)) {
            generateMethodDeclaration(scope, current, closed, false);
         }
         else thirdPassRequired = true;
      }

      current = current.nextNode();
   }

   //COMPILER MAGIC : if strong signature is declared - the compiler should contain the virtual multi method
   if (implicitMultimethods.count() > 0) {
      injectVirtualMethods(node, methodKey, scope, scope.reference, scope.info, implicitMultimethods);
   }

   // third pass - do not include overwritten template-based methods
   if (thirdPassRequired) {
      current = node.firstChild();
      while (current != SyntaxKey::None) {
         if (current == methodKey && current.existChild(SyntaxKey::Autogenerated)) {
            generateMethodDeclaration(scope, current, closed, true);
         }
         current = current.nextNode();
      }
   }

   //COMPILER MAGIC : if byref handler / async invoker is declared - the compiler must declare the virtual multi method
   if (implicitMultimethods.count() > 0) {
      declareVirtualMethods(/*node, methodKey, scope, scope.reference, */scope.info, implicitMultimethods);
   }

   if (implicitMultimethods.count() > 0)
      verifyMultimethods(scope, node, methodKey, scope.info, implicitMultimethods);
}

static bool isValueOperation(Compiler::Scope& scope, mssg_t message)
{
   ref_t signRef = 0;
   ustr_t actionName = scope.module->resolveAction(getAction(message), signRef);

   return actionName.compare(VALUE_MESSAGE);
}

void Compiler :: defineOptMethodAttributes(ClassScope& scope, SyntaxNode current)
{
   mssg_t message = current.arg.reference;
   bool isProp = (message & PREFIX_MESSAGE_MASK) == PROPERTY_MESSAGE;

   // check for possible field getter
   if (message == scope.moduleScope->buildins.value_message) {
      scope.info.attributes.exclude({ message, ClassAttribute::FieldGetter });

      Interpreter interpreter(scope.moduleScope, _logic);

      ObjectInfo retVal = evalExpression(interpreter, scope, current.findChild(SyntaxKey::ReturnExpression).firstChild(), {}, true);
      switch (retVal.kind) {
         case ObjectKind::FieldAddress:
         case ObjectKind::Field:
         case ObjectKind::ReadOnlyFieldAddress:
         case ObjectKind::ReadOnlyField:
            scope.info.attributes.add({ current.arg.reference, ClassAttribute::FieldGetter }, retVal.argument);
            break;
         default:
            break;
      }
   }
   else if (isProp && getArgCount(message) == 2 && isValueOperation(scope, message)) {
      scope.info.attributes.exclude({ message, ClassAttribute::FieldSetter });

      SyntaxNode bodyNode = current.firstChild(SyntaxKey::ScopeMask);
      SyntaxNode exprNode = bodyNode.firstChild();
      if (bodyNode == SyntaxKey::CodeBlock && exprNode == SyntaxKey::Expression && exprNode.nextNode().compare(SyntaxKey::EOP, SyntaxKey::None)
         && exprNode.firstChild() == SyntaxKey::AssignOperation) 
      {
         SyntaxNode objNode = exprNode.firstChild().firstChild();
         SyntaxNode valNode = objNode.nextNode();

         Interpreter interpreter(scope.moduleScope, _logic);

         MethodScope methodScope(&scope);
         initializeMethod(scope, methodScope, current);

         ObjectInfo target = evalExpression(interpreter, methodScope, objNode, {}, true);
         ObjectInfo source = evalExpression(interpreter, methodScope, valNode, {}, true);
         if ((source.kind == ObjectKind::Param || source.kind == ObjectKind::ParamAddress) && target.typeInfo == source.typeInfo) {
            switch (target.kind) {
               case ObjectKind::FieldAddress:
               case ObjectKind::Field:
                  scope.info.attributes.add({ message, ClassAttribute::FieldSetter }, target.argument);
                  break;
               default:
                  break;
            }
         }
      }
   }
}

void Compiler::generateClassDeclaration(ClassScope& scope, SyntaxNode node, ref_t declaredFlags)
{
   bool closed = test(scope.info.header.flags, elClosed);

   if (scope.isClassClass()) {
      // generate static fields
      generateClassFields(scope, node, false);
   }
   else {
      // HOTFIX : flags / fields should be compiled only for the class itself
      generateClassFlags(scope, declaredFlags);

      // generate fields
      generateClassFields(scope, node, SyntaxTree::countChild(node, SyntaxKey::Field) == 1);

      if (test(declaredFlags, elTemplatebased)) {
         ref_t templateRef = node.findChild(SyntaxKey::SourceRef).arg.reference;
         if (templateRef)
            scope.addAttribute(ClassAttribute::SourceTemplateRef, templateRef);
      }
   }

   injectVirtualCode(node, scope, closed);

   if (scope.isClassClass()) {
      generateMethodDeclarations(scope, node, SyntaxKey::StaticMethod, false);
      generateMethodDeclarations(scope, node, SyntaxKey::Constructor, false);
   }
   else {
      generateMethodDeclarations(scope, node, SyntaxKey::Method, closed);
   }

   bool emptyStructure = false;
   bool customDispatcher = false;
   bool withAbstractMethods = false;
   mssg_t mixedUpVariadicMessage = 0;
   _logic->validateClassDeclaration(*scope.moduleScope, _errorProcessor, scope.info,
      emptyStructure, customDispatcher, withAbstractMethods, mixedUpVariadicMessage);
   if (withAbstractMethods)
      scope.raiseError(errAbstractMethods, node);
   if (emptyStructure)
      scope.raiseError(errEmptyStructure, node.findChild(SyntaxKey::Name));
   if (customDispatcher)
      scope.raiseError(errDispatcherInInterface, node.findChild(SyntaxKey::Name));
   if (mixedUpVariadicMessage) {
      IdentifierString messageName;
      ByteCodeUtil::resolveMessageName(messageName, scope.module, mixedUpVariadicMessage);

      _errorProcessor->info(infoMixedUpVariadic, *messageName);

      scope.raiseError(errMixedUpVariadicMessage, node.findChild(SyntaxKey::Name));
   }

   _logic->tweakClassFlags(*scope.moduleScope, scope.reference, scope.info, scope.isClassClass());

   // generate operation list if required
   _logic->injectOverloadList(this, *scope.moduleScope, scope.info, scope.reference);
}

void Compiler::generateClassFlags(ClassScope& scope, ref_t declaredFlags)
{
   scope.info.header.flags |= declaredFlags;

   if (test(scope.info.header.flags, elExtension)) {
      scope.info.header.flags |= elSealed;
      scope.addAttribute(ClassAttribute::ExtensionRef, scope.extensionClassRef);
   }
}

void Compiler::generateClassStaticField(ClassScope& scope, SyntaxNode node, FieldAttributes& attrs)
{
   ustr_t name = node.findChild(SyntaxKey::Name).firstChild(SyntaxKey::TerminalMask).identifier();
   if (scope.info.statics.exist(name)) {
      if (attrs.ignoreDuplicates) {
         node.setKey(SyntaxKey::Idle);
      }
      else scope.raiseError(errDuplicatedField, node);

      return;
   }

   TypeInfo typeInfo = attrs.typeInfo;
   bool isConst = attrs.isConstant;

   if (attrs.size < 0) {
      if (!attrs.inlineArray) {
         typeInfo.typeRef = resolveArrayTemplate(*scope.moduleScope, attrs.typeInfo.typeRef, attrs.typeInfo.nillable, true, false);
      }
      else scope.raiseError(errIllegalField, node);
   }

   if (isConst) {
      // NOTE : the index is zero for the constants
      // NOTE : INVALID_REF indicates that the value should be assigned later
      scope.info.statics.add(name, { 0, typeInfo, INVALID_REF });
   }
   else {
      // if it is a static field
      ref_t staticRef = node.arg.reference;
      if (!staticRef) {
         // generate static reference
         IdentifierString staticName(scope.module->resolveReference(scope.reference) + 1);
         staticName.append(STATICFIELD_POSTFIX);

         staticRef = scope.moduleScope->mapAnonymous(*staticName);

         node.setArgumentReference(staticRef);
      }

      if (attrs.isThreadStatic) {
         // NOTE : MID_OFFSET indicates the sealed thread static field
         scope.info.statics.add(name, { MID_OFFSET, typeInfo, staticRef });
      }
      // NOTE : MAX_OFFSET indicates the sealed static field
      else scope.info.statics.add(name, { MAX_OFFSET, typeInfo, staticRef });
   }
}

static inline bool isInterface(int flagMask)
{
   return flagMask == elInterface || flagMask == elWeakInterface;
}

bool Compiler::generateClassField(ClassScope& scope, FieldAttributes& attrs, ustr_t name, int sizeHint,
   TypeInfo typeInfo, bool singleField)
{
   int offset = 0;
   bool  embeddable = attrs.isEmbeddable;
   bool  readOnly = attrs.isReadonly;
   bool  privateOne = attrs.privateOne;
   ref_t flags = scope.info.header.flags;

   // a role / interface cannot have fields
   if (test(flags, elStateless) || isInterface(flags & elDebugMask))
      return false;

   SizeInfo sizeInfo = {};
   if (typeInfo.typeRef == V_AUTO) {

   }
   else if (typeInfo.isPrimitive()) {
      if (!sizeHint) {
         return false;
      }
      // for primitive types size should be specified
      else sizeInfo.size = sizeHint;
   }
   else if (typeInfo.typeRef && !typeInfo.nillable)
      sizeInfo = _logic->defineStructSize(*scope.moduleScope, typeInfo.typeRef);

   if (attrs.fieldArray) {
      if (attrs.size > 0) {
         sizeInfo.size *= attrs.size;

         typeInfo.elementRef = typeInfo.typeRef;
         typeInfo.typeRef = _logic->definePrimitiveArray(*scope.moduleScope, typeInfo.elementRef,
            true);
         typeInfo.constant = test(scope.info.header.flags, elReadOnlyRole);
      }
      else return false;
   }

   if (test(flags, elWrapper) && scope.info.fields.count() > 0) {
      // wrapper may have only one field
      return false;
   }
   else if (embeddable && !attrs.fieldArray) {
      if (!singleField || scope.info.fields.count() > 0)
         return false;

      // if the sealed class has only one strong typed field (structure) it should be considered as a field wrapper
      if (test(scope.info.header.flags, elSealed)) {
         scope.info.header.flags |= elWrapper;
         if (sizeInfo.size > 0 && !test(scope.info.header.flags, elNonStructureRole))
            scope.info.header.flags |= elStructureRole;
      }
   }

   // a class with a dynamic length structure must have no fields
   if (test(scope.info.header.flags, elDynamicRole)) {
      if (scope.info.size == 0 && scope.info.fields.count() == 0) {
         // compiler magic : turn a field declaration into an array or string one
         if (sizeInfo.size > 0 && !test(scope.info.header.flags, elNonStructureRole)) {
            scope.info.header.flags |= elStructureRole;
            scope.info.size = -sizeInfo.size;
         }

         typeInfo.elementRef = typeInfo.typeRef;

         typeInfo.typeRef = _logic->definePrimitiveArray(*scope.moduleScope, typeInfo.elementRef,
            test(scope.info.header.flags, elStructureRole));
         typeInfo.constant = test(scope.info.header.flags, elReadOnlyRole) || readOnly;

         scope.info.fields.add(name, { -2, typeInfo, readOnly, privateOne });
      }
      else return false;
   }
   else {
      if (scope.info.fields.exist(name)) {
         return false;
      }

      // if it is a structure field
      if (test(scope.info.header.flags, elStructureRole)) {
         if (sizeInfo.size <= 0)
            return false;

         if (scope.info.size != 0 && scope.info.fields.count() == 0)
            return false;

         // padding
         if (!test(flags, elPacked)) {
            if (sizeInfo.size == 8 && !sizeInfo.numeric) {
               // HOTFIX : align the complex structure as 4/8 alignment (depending on the platform)
               scope.info.size += _logic->definePadding(*scope.moduleScope, scope.info.size, scope.moduleScope->ptrSize);
            }
            else scope.info.size += _logic->definePadding(*scope.moduleScope, scope.info.size, attrs.fieldArray ? sizeInfo.size / attrs.size : sizeInfo.size);
         }

         offset = scope.info.size;
         scope.info.size += sizeInfo.size;
         scope.info.fields.add(name, { offset, typeInfo, readOnly, privateOne });

         if (typeInfo.isPrimitive())
            _logic->tweakPrimitiveClassFlags(scope.info, typeInfo.typeRef);
      }
      else {
         // primitive / virtual classes cannot be declared
         if (sizeInfo.size != 0 && typeInfo.isPrimitive())
            return false;

         scope.info.header.flags |= elNonStructureRole;

         offset = scope.info.fields.count();
         scope.info.fields.add(name, { offset, typeInfo, readOnly, privateOne });
      }
   }

   return true;
}

DeclResult Compiler::checkAndGenerateClassField(ClassScope& scope, /*SyntaxNode node, */ustr_t name,
   FieldAttributes& attrs, bool singleField)
{
   TypeInfo typeInfo = attrs.typeInfo;
   int   sizeHint = attrs.size;

   if (sizeHint == -1) {
      if (singleField && attrs.inlineArray) {
         scope.info.header.flags |= elDynamicRole;
      }
      else if (!test(scope.info.header.flags, elStructureRole)) {
         typeInfo.typeRef = resolveArrayTemplate(*scope.moduleScope, attrs.typeInfo.typeRef, attrs.typeInfo.nillable, true, false);
         typeInfo.nillable = false;
      }
      else return DeclResult::Illegal;

      sizeHint = 0;
   }

   if (scope.info.fields.exist(name)) {
      return DeclResult::Duplicate;
   }

   if (!generateClassField(scope, attrs, name, sizeHint, typeInfo, singleField)) {
      return DeclResult::Illegal;
   }

   if (attrs.privateOne)
      scope.withPrivateField = true;

   return DeclResult::Success;
}

void Compiler::generateClassFields(ClassScope& scope, SyntaxNode node, bool singleField)
{
   bool isClassClassMode = scope.isClassClass();

   SyntaxNode current = node.firstChild();
   while (current != SyntaxKey::None) {
      if (current.key == SyntaxKey::Field) {
         FieldAttributes attrs = {};
         declareFieldAttributes(scope, current, attrs);

         if ((attrs.isConstant && !isClassClassMode) || attrs.isStatic || attrs.isThreadStatic) {
            generateClassStaticField(scope, current, attrs);
         }
         else if (!isClassClassMode) {
            DeclResult result = DeclResult::Success;
            if (attrs.privateOne) {
               IdentifierString privateName(current.findChild(SyntaxKey::Name).firstChild(SyntaxKey::TerminalMask).identifier(), "$");
               privateName.appendHex(scope.info.inheritLevel);

               result = checkAndGenerateClassField(scope, /*current, */*privateName, attrs, singleField);
            }
            else result = checkAndGenerateClassField(scope, /*current, */current.findChild(SyntaxKey::Name).firstChild(SyntaxKey::TerminalMask).identifier(), attrs, singleField);

            switch (result) {
               case Duplicate:
                  if (attrs.autogenerated) {
                     current.setKey(SyntaxKey::Idle);
                  }
                  else scope.raiseError(errDuplicatedField, current);
                  break;
               case Illegal:
                  scope.raiseError(errIllegalField, current);
                  break;
               default:
                  break;
            }
         }
      }

      current = current.nextNode();
   }

   // align the struct size if it is not a wrapper
   if (test(scope.info.header.flags, elStructureRole) && !testany(scope.info.header.flags, elDynamicRole | elWrapper)) {
      scope.info.size = align(scope.info.size, scope.moduleScope->ptrSize);
   }
}

void Compiler::declareSymbol(SymbolScope& scope, SyntaxNode node)
{
   declareSymbolAttributes(scope, node, false);
   declareSymbolMetaInfo(scope, node);

   if (scope.type == SymbolKind::ExternVar) {
      auto externalInfo = mapExternalVariable(scope, node, 0);

      scope.info.symbolType = SymbolType::External;
      scope.info.valueRef = externalInfo.reference;

      // external variable must be handled only in declaration pass
      node.setKey(SyntaxKey::Idle);
   }

   scope.save();
}

void Compiler::declareClassParent(ref_t parentRef, ClassScope& scope, SyntaxNode baseNode)
{
   scope.info.header.parentRef = parentRef;
   InheritResult res = InheritResult::irSuccessfull;
   if (scope.info.header.parentRef != 0) {
      res = inheritClass(scope, scope.info.header.parentRef/*, ignoreFields*/, test(scope.info.header.flags, elVirtualVMT));
   }

   //if (res == irObsolete) {
   //   scope.raiseWarning(wrnObsoleteClass, node.Terminal());
   //}
   //if (res == irInvalid) {
   //   scope.raiseError(errInvalidParent/*, baseNode*/);
   //}
   /*else */if (res == InheritResult::irSealed) {
      scope.raiseError(errSealedParent, baseNode);
   }
   else if (res == InheritResult::irUnsuccessfull)
      scope.raiseError(errUnknownBaseClass, baseNode);

   scope.info.header.flags &= ~elTemplatebased; // reset the flag by inheriting a template based class
}

void Compiler::importCode(Scope& scope, SyntaxNode node, SyntaxNode& importNode)
{
   //Interpreter interpreter(scope.moduleScope, _logic);

   ObjectInfo retVal = evalObject(/*interpreter, */scope, node);

   //ObjectInfo retVal = mapObject(scope, node, EAttr::NoTypeAllowed);
   switch (retVal.kind) {
      case ObjectKind::InternalProcedure:
         importNode.setArgumentReference(retVal.reference);
         break;
      default:
         scope.raiseError(errInvalidSyntax, node);
         break;
   }
}

void Compiler::declareMetaInfo(Scope& scope, SyntaxNode node)
{
   SyntaxNode current = node.firstChild();
   while (current != SyntaxKey::None) {
      switch (current.key) {
         case SyntaxKey::InlineTemplate:
            if (!importInlineTemplate(scope, current, INLINE_PREFIX, node))
               scope.raiseError(errUnknownTemplate, current);

            break;
         case SyntaxKey::MetaExpression:
         {
            MetaScope metaScope(&scope, Scope::ScopeLevel::Namespace);

            evalStatement(metaScope, current);
            break;
         }
         default:
            break;
      }

      current = current.nextNode();
   }
}

bool Compiler :: declareMemberPostfix(Scope& scope, SyntaxNode current, SyntaxNode& target, ustr_t postfix)
{
   return importMemberTemplate(scope, current, postfix, target)
      || importInlineTemplate(scope, current, INLINE_PREFIX, target);
}

void Compiler :: declareFieldMetaInfo(FieldScope& scope, SyntaxNode node)
{
   SyntaxNode current = node.firstChild();
   while (current != SyntaxKey::None) {
      switch (current.key) {
         case SyntaxKey::InlineTemplate:
            // NOTE : that node variable can be updated inside importPropertyTemplate, pointing to a actual field!
            if (!declareMemberPostfix(scope, current, node, INLINE_PROPERTY_PREFIX))
               scope.raiseError(errUnknownTemplate, node);

            break;
         case SyntaxKey::InlinePropertyTemplate:
            // NOTE : that node variable can be updated inside importPropertyTemplate, pointing to a actual field!
            if (!importMemberTemplate(scope, current, INLINE_PROPERTY_PREFIX,
               node))
            {
               scope.raiseError(errUnknownTemplate, node);
            }
            break;
         case SyntaxKey::MetaExpression:
         {
            MetaScope metaScope(&scope, Scope::ScopeLevel::Field);

            evalStatement(metaScope, current);
            break;
         }
         case SyntaxKey::MetaDictionary:
            declareDictionary(scope, current, Visibility::Public, Scope::ScopeLevel::Field, false);
            break;
         case SyntaxKey::SharedMetaDictionary:
            declareDictionary(scope, current, Visibility::Public, Scope::ScopeLevel::Field, true);
            break;
         case SyntaxKey::ArrayType:
            if (current.nextNode() == SyntaxKey::identifier)
               current = current.nextNode();
            break;
         case SyntaxKey::Name:
         case SyntaxKey::Type:
         case SyntaxKey::NullableType:
         case SyntaxKey::TemplateType:
         case SyntaxKey::Attribute:
         case SyntaxKey::Dimension:
         case SyntaxKey::EOP:
         case SyntaxKey::Autogenerated:
            break;
         default:
            scope.raiseError(errInvalidSyntax, node);
            break;
      }

      current = current.nextNode();
   }
}

void Compiler :: declareShortcutMetaInfo(Scope& scope, SyntaxNode node)
{
   SyntaxNode current = node.firstChild();
   while (current != SyntaxKey::None) {
      switch (current.key) {
         case SyntaxKey::InlineTemplate:
            if (!importInlineTemplate(scope, current, INLINE_PREFIX, node))
               scope.raiseError(errUnknownTemplate, node);

            current.setKey(SyntaxKey::Idle);
            break;
         case SyntaxKey::ImportStatement:
            if (declareImport(scope, current)) {
               current.setKey(SyntaxKey::Idle);
            }
            else scope.raiseError(errInvalidSyntax, current);
            break;
         default:
            break;
      }

      current = current.nextNode();
   }
}

void Compiler :: declareImportedMetaInfo(Scope& scope, SyntaxNode node, ustr_t importedNs)
{
   SyntaxNode current = node.findChild(SyntaxKey::InlineTemplate);
   if (current == SyntaxKey::None)
      return;

   SyntaxNode parentNode = node.parentNode();

   ReferenceName virtualRef(importedNs, NAMESPACE_REF);
   auto sectionInfo = scope.moduleScope->getSection(*virtualRef, mskMetaExtensionRef, true);
   if (!sectionInfo.module)
      return;

   ustr_t subNs = importedNs.str() + sectionInfo.module->name().length();

   TypeList symbols;
   sectionInfo.module->forEachReference(&symbols, &subNs, [](ModuleBase* module, ref_t reference, void* arg1, void* arg2)
      {
         TypeList* list = (TypeList*)arg1;
         ustr_t* ns = (ustr_t*)arg2;

         auto referenceName = module->resolveReference(reference);
         if (isWeakReference(referenceName) && NamespaceString::compareNs(referenceName, *ns)) {
            if (referenceName.findStr(INLINE_CLASSNAME) != NOTFOUND_POS)
               return;

            if (module->mapSection(reference | mskSymbolRef, true)) {
               list->add(reference);
            }
         }
      });

   for (auto it = symbols.start(); !it.eof(); ++it) {
      IdentifierString fullName(sectionInfo.module->name(), sectionInfo.module->resolveReference(*it));

      SyntaxNode symbolNode = parentNode.appendChild(SyntaxKey::Symbol, scope.moduleScope->mapAnonymous());
      SyntaxTreeWriter symbolWriter(symbolNode);
      SyntaxTree::copyNodeSafe(symbolWriter, current, true);

      SyntaxNode exprNode = symbolNode.appendChild(SyntaxKey::GetExpression);
      exprNode.appendChild(SyntaxKey::Object).appendChild(SyntaxKey::globalreference, *fullName);
   }

   current.setKey(SyntaxKey::Idle);
}

void Compiler::declareSymbolMetaInfo(SymbolScope& scope, SyntaxNode node)
{
   SyntaxNode current = node.firstChild();
   while (current != SyntaxKey::None) {
      switch (current.key) {
         case SyntaxKey::InlineTemplate:
            if (!importInlineTemplate(scope, current, INLINE_PREFIX, node))
               scope.raiseError(errUnknownTemplate, node);
            break;
         case SyntaxKey::MetaExpression:
         {
            MetaScope metaScope(&scope, Scope::ScopeLevel::Symbol);

            evalStatement(metaScope, current);
            break;
         }
         case SyntaxKey::MetaDictionary:
            declareDictionary(scope, current, Visibility::Public, Scope::ScopeLevel::Symbol, false);
            break;
         case SyntaxKey::SharedMetaDictionary:
            declareDictionary(scope, current, Visibility::Public, Scope::ScopeLevel::Symbol, true);
            break;            
         default:
            //   scope.raiseError(errInvalidSyntax, node);
            break;
      }

      current = current.nextNode();
   }
}

void Compiler::declareMethodMetaInfo(MethodScope& scope, SyntaxNode node)
{
   bool withoutBody = false;

   SyntaxNode current = node.firstChild();
   SyntaxNode noBodyNode = {};
   while (current != SyntaxKey::None) {
      switch (current.key) {
         case SyntaxKey::InlineTemplate:
            if (!declareMemberPostfix(scope, current, node, INLINE_METHOD_PREFIX))
               scope.raiseError(errUnknownTemplate, node);

            break;
         case SyntaxKey::IncludeStatement:
            if (withoutBody) {
               noBodyNode.setKey(SyntaxKey::Importing);
               importCode(scope, current.firstChild(), noBodyNode);
            }
            else scope.raiseError(errInvalidSyntax, node);

            break;
         case SyntaxKey::MetaExpression:
         {
            MetaScope metaScope(&scope, Scope::ScopeLevel::Method);

            evalStatement(metaScope, current);
            break;
         }
         case SyntaxKey::MetaDictionary:
            declareDictionary(scope, current, Visibility::Public, Scope::ScopeLevel::Method, false);
            break;
         case SyntaxKey::SharedMetaDictionary:
            declareDictionary(scope, current, Visibility::Public, Scope::ScopeLevel::Method, true);
            break;
         case SyntaxKey::WithoutBody:
            withoutBody = true;
            noBodyNode = current;
            break;
         default:
            break;
      }

      current = current.nextNode();
   }
}

void Compiler::declareParameter(MethodScope& scope, SyntaxNode current, bool withoutWeakMessages,
   bool declarationMode, bool& variadicMode, bool& weakSignature, bool& noSignature,
   pos_t& paramCount, ref_t* signature, size_t& signatureLen, bool& nillable)
{
   int index = 1 + scope.parameters.count();

   SizeInfo sizeInfo = {};
   TypeInfo paramTypeInfo = {};
   declareArgumentAttributes(scope, current, paramTypeInfo, declarationMode);

   // NOTE : an extension method must be strong-resolved
   if (withoutWeakMessages && !paramTypeInfo.typeRef) {
      paramTypeInfo.typeRef = scope.moduleScope->buildins.superReference;
   }
   else noSignature = false;

   if (!paramTypeInfo.typeRef) {
      paramTypeInfo.typeRef = scope.moduleScope->buildins.superReference;
   }
   else weakSignature = false;

   ustr_t terminal = current.findChild(SyntaxKey::Name).firstChild(SyntaxKey::TerminalMask).identifier();
   if (emptystr(terminal))
      scope.raiseError(errInvalidSyntax, current);
   
   if (scope.parameters.exist(terminal))
      scope.raiseError(errDuplicatedLocal, current);

   paramCount++;
   if (paramCount >= ARG_COUNT || variadicMode)
      scope.raiseError(errTooManyParameters, current);

   if (paramTypeInfo.typeRef == V_ARGARRAY) {
      // to indicate open argument list
      variadicMode = true;

      if (isPrimitiveRef(paramTypeInfo.elementRef)) {
         signature[signatureLen++] = resolvePrimitiveType(*scope.moduleScope, { paramTypeInfo.elementRef }, declarationMode);
      }
      else signature[signatureLen++] = paramTypeInfo.elementRef;
   }
   else if (paramTypeInfo.isPrimitive()) {
      // primitive arguments should be replaced with wrapper classes
      signature[signatureLen++] = resolvePrimitiveType(*scope.moduleScope, paramTypeInfo, declarationMode);
   }
   else signature[signatureLen++] = paramTypeInfo.typeRef;

   nillable |= paramTypeInfo.nillable;

   if (signature[signatureLen - 1] && !variadicMode && !nillable)
      sizeInfo = _logic->defineStructSize(*scope.moduleScope, signature[signatureLen - 1]);

   scope.parameters.add(terminal, Parameter(index, paramTypeInfo, sizeInfo.size,
      paramTypeInfo.typeRef == V_OUTWRAPPER));
}

void Compiler :: declareParameters(MethodScope& scope, SyntaxNode node, bool withoutWeakMessages, bool declarationMode,
   bool& variadicMode, bool& weakSignature, bool& noSignature, pos_t& paramCount, size_t& signatureLen, ref_t* signature)
{
   int argMask = 1;
   int nillableArgs = 0;

   // if method has an argument list
   SyntaxNode current = node.findChild(SyntaxKey::Parameter);
   while (current != SyntaxKey::None) {
      if (current == SyntaxKey::Parameter) {
         bool nillable = false;
         declareParameter(scope, current, withoutWeakMessages,
            declarationMode, variadicMode, weakSignature, noSignature,
            paramCount, signature, signatureLen, nillable);

         if (nillable)
         {
            nillableArgs |= argMask;
         }
      }
      else break;

      current = current.nextNode();
      argMask <<= 1;
   }

   if (nillableArgs)
      scope.info.nillableArgs = nillableArgs;
}

void Compiler :: declareVMTMessage(MethodScope& scope, SyntaxNode node, bool withoutWeakMessages, bool declarationMode, bool templateBasedMode)
{
   IdentifierString actionStr;
   ref_t            actionRef = 0;
   ref_t            flags = 0;

   ref_t            signature[ARG_COUNT] = {};
   size_t           signatureLen = 0;

   bool             unnamedMessage = false;

   SyntaxNode nameNode = node.findChild(SyntaxKey::Name);
   SyntaxNode terminal = nameNode.firstChild(SyntaxKey::TerminalMask);

   if (terminal.key == SyntaxKey::identifier) {
      actionStr.copy(terminal.identifier());
   }
   else unnamedMessage = true;

   bool constantConversion = false;
   bool weakSignature = true;
   bool variadicMode = false;
   pos_t paramCount = 0;
   if (scope.checkHint(MethodHint::Extension)) {
      ClassScope* classScope = Scope::getScope<ClassScope>(scope, Scope::ScopeLevel::Class);

      // COMPILER MAGIC : for an extension method, self is a parameter
      paramCount++;

      signature[0] = classScope->extensionClassRef;
      signatureLen++;

      weakSignature = false;

      auto sizeInfo = _logic->defineStructSize(*scope.moduleScope, signature[0]);
      scope.parameters.add(*scope.moduleScope->selfVar, { 1, { signature[0] }, sizeInfo.size });

      flags |= FUNCTION_MESSAGE;
   }

   bool mixinFunction = false;
   bool noSignature = true; // NOTE : is similar to weakSignature except if withoutWeakMessages=true

   declareParameters(scope, node, withoutWeakMessages, declarationMode, 
      variadicMode, weakSignature, noSignature, paramCount, signatureLen, signature);

   // if the signature consists only of generic parameters - ignore it
   if (weakSignature)
      signatureLen = 0;

   // HOTFIX : do not overwrite the message on the second pass
   if (scope.message == 0) {
      if (scope.checkType(MethodHint::Dispatcher)) {
         if (paramCount == 0 && unnamedMessage) {
            actionRef = getAction(scope.moduleScope->buildins.dispatch_message);
            unnamedMessage = false;
         }
         else scope.raiseError(errIllegalMethod, node);
      }
      else if (scope.checkHint(MethodHint::Conversion)) {
         if (paramCount == 0 && unnamedMessage) {
            if (scope.checkHint(MethodHint::Generic)/* && scope.checkHint(MethodHint::Generic)*/) {
               if (signatureLen > 0 || !unnamedMessage || scope.checkHint(MethodHint::Function))
                  scope.raiseError(errInvalidHint, node);

               actionStr.copy(GENERIC_PREFIX);
               flags |= CONVERSION_MESSAGE;
            }
            else if (scope.info.outputRef) {
               ref_t signatureRef = scope.moduleScope->module->mapSignature(&scope.info.outputRef, 1, false);
               actionRef = scope.moduleScope->module->mapAction(CAST_MESSAGE, signatureRef, false);
               flags |= CONVERSION_MESSAGE;
            }
            else scope.raiseError(errIllegalMethod, node);

            unnamedMessage = false;
         }
         else if (variadicMode && paramCount == 1 && unnamedMessage && signature[0] == scope.moduleScope->buildins.superReference) {
            constantConversion = true;
            unnamedMessage = false;

            actionStr.copy("$");
            actionStr.append(CONSTRUCTOR_MESSAGE);
            flags |= FUNCTION_MESSAGE;
            scope.info.hints |= (ref_t)MethodHint::Constructor;
            scope.info.hints |= (ref_t)MethodHint::Interpolator;
         }
         else if (paramCount == 1 && !unnamedMessage && signature[0] == scope.moduleScope->buildins.literalReference) {
            constantConversion = true;

            actionStr.append(CONSTRUCTOR_MESSAGE);
            flags |= FUNCTION_MESSAGE;
            scope.info.hints |= (ref_t)MethodHint::Constructor;
         }
         else scope.raiseError(errIllegalMethod, node);
      }
      else if (scope.checkHint(MethodHint::Static) && scope.checkHint(MethodHint::Constructor) && unnamedMessage) {
         if (paramCount > 0)
            scope.raiseError(errInvalidOperation, node);

         ClassScope* classScope = Scope::getScope<ClassScope>(scope, Scope::ScopeLevel::Class);

         // HOTFIX : it is a special type of constructor, so constructor hint must be removed
         scope.info.hints &= ~(ref_t)MethodHint::Constructor;

         actionStr.copy(CLASS_INIT_MESSAGE);
         unnamedMessage = false;
         flags |= FUNCTION_MESSAGE;
         flags |= STATIC_MESSAGE;

         node.parentNode().insertNode(SyntaxKey::HasStaticConstructor, 1);

         addStaticInitializerMethod(*classScope, node);
      }
      else if (scope.checkHint(MethodHint::Constructor) && unnamedMessage) {
         actionStr.copy(CONSTRUCTOR_MESSAGE);
         unnamedMessage = false;
         flags |= FUNCTION_MESSAGE;

         if (MethodInfo::checkVisibility(scope.info, MethodHint::Internal)) {
            if (_verbose) {
               _errorProcessor->info(infoInternalDefConstructor, *actionStr);
            }
            scope.raiseError(errIllegalConstructor, node);
         }
      }
      else if (scope.checkHint(MethodHint::Generic)) {
         if (signatureLen > 0 || !unnamedMessage || scope.checkHint(MethodHint::Function))
            scope.raiseError(errInvalidHint, node);

         actionStr.copy(GENERIC_PREFIX);
         unnamedMessage = false;
      }
      else if (scope.checkHint(MethodHint::Function)) {
         if (!unnamedMessage)
            scope.raiseError(errInvalidHint, node);

         actionStr.copy(INVOKE_MESSAGE);

         flags |= FUNCTION_MESSAGE;
         unnamedMessage = false;

         // Compiler Magic : if it is a generic closure - ignore fixed argument
         if (scope.checkHint(MethodHint::Mixin)) {
            if (variadicMode && validateGenericClosure(signature, signatureLen)) {
               signatureLen = 1;
               mixinFunction = true;
            }
            // mixin function should have a homogeneous signature (i.e. same types) and be variadic
            else scope.raiseError(errIllegalMethod, node);
         }
      }

      if (scope.checkHint(MethodHint::Internal) && scope.checkHint(MethodHint::Indexed)) {
         flags |= STATIC_MESSAGE;
      }

      if (scope.checkHint(MethodHint::GetAccessor) || scope.checkHint(MethodHint::SetAccessor)) {
         flags |= PROPERTY_MESSAGE;
      }

      if (scope.checkHint(MethodHint::Mixin) && !scope.checkHint(MethodHint::Function))
         // only mixin function is supported
         scope.raiseError(errIllegalMethod, node);

      if (variadicMode)
         flags |= VARIADIC_MESSAGE;

      if (scope.checkHint(MethodHint::RetOverload)) {
         if (!scope.info.outputRef || (weakSignature && paramCount > 0))
            scope.raiseError(errIllegalMethod, node);

         // COMPILER MAGIC : if the message is marked as multiret - it turns into outref return handler
         // NOTE : it should contain the specific return type
         TypeInfo refType = { V_OUTWRAPPER, scope.info.outputRef, false, scope.checkHint(MethodHint::Nillable) };

         int offset = scope.parameters.count() + 1u;
         scope.parameters.add(RETVAL_ARG, { offset, refType, 0 });

         signature[signatureLen++] = resolvePrimitiveType(*scope.moduleScope, refType, true);
         paramCount++;

         scope.info.hints |= (ref_t)MethodHint::VirtualReturn;
      }

      if (MethodInfo::checkVisibility(scope.info, MethodHint::Internal)) {
         actionStr.insert("$$", 0);
         if (templateBasedMode) {
            ReferenceProperName ns;
            _logic->retrieveTemplateNs(*scope.moduleScope, scope.getClassRef(), ns);
            actionStr.insert(*ns, 0);
         }
         else actionStr.insert(scope.module->name(), 0);
         actionStr.replaceAll('\'', '@', 0);
      }
      else if (MethodInfo::checkVisibility(scope.info, MethodHint::Protected)) {
         if (actionStr.compare(CONSTRUCTOR_MESSAGE) && paramCount == 0) {
            //HOTFIX : protected default constructor has a special name
            actionStr.copy(CONSTRUCTOR_MESSAGE2);
         }
         else {
            // check if protected method already declared
            mssg_t publicMessage = mapMethodName(scope, paramCount, *actionStr, actionRef, flags,
               signature, signatureLen, withoutWeakMessages, noSignature);

            mssg_t declaredMssg = scope.getAttribute(publicMessage, ClassAttribute::ProtectedAlias);
            if (!declaredMssg) {
               ustr_t className = scope.module->resolveReference(scope.getClassRef());

               actionStr.insert("$$", 0);
               actionStr.insert(className + 1, 0);
               actionStr.insert("@", 0);
               actionStr.insert(scope.module->name(), 0);
               actionStr.replaceAll('\'', '@', 0);
            }
            else scope.message = declaredMssg;
         }
      }
      else if (MethodInfo::checkVisibility(scope.info, MethodHint::Private)) {
         flags |= STATIC_MESSAGE;
      }

      if (!scope.message) {
         scope.message = mapMethodName(scope, paramCount, *actionStr, actionRef, flags,
            signature, signatureLen, withoutWeakMessages, noSignature);
         if (unnamedMessage || !scope.message)
            scope.raiseError(errIllegalMethod, node);
      }

      // if it is an explicit constant conversion
      if (constantConversion) {
         addExtensionMessage(scope, scope.message, scope.getClassRef(), scope.message,
            scope.getClassVisibility() != Visibility::Public);
      }

      if (mixinFunction) {
         // Compiler Magic : if it is a mixin function - argument size cannot be directly defined
         scope.message = overwriteArgCount(scope.message, 0);
      }

      if (!weakSignature && !noSignature)
         scope.info.extra_hints |= (ref_t)MethodExtraHint::EnforcedNillableArgs;
   }
}

void Compiler :: declareIteratorMessage(MethodScope& scope/*, SyntaxNode node*/)
{
   ref_t itAction = scope.module->mapAction(NEXT_MESSAGE, 0, false);
   scope.message = encodeMessage(itAction, 1, 0);

   scope.info.outputRef = scope.moduleScope->branchingInfo.typeRef;
   scope.info.hints |= (ref_t)MethodHint::Yieldable;
   scope.nestedMode = true;
}

void Compiler :: declareMethod(MethodScope& methodScope, SyntaxNode node, bool abstractMode,
   bool staticNotAllowed, bool yieldMethodNotAllowed)
{
   if (methodScope.checkHint(MethodHint::Static)) {
      if (staticNotAllowed)
         methodScope.raiseError(errIllegalStaticMethod, node);

      node.setKey(SyntaxKey::StaticMethod);

      methodScope.info.hints |= (ref_t)MethodHint::Normal;
   }
   else if (methodScope.checkHint(MethodHint::Constructor)) {
      if (abstractMode && !methodScope.isPrivate() && !methodScope.isProtected()) {
         // abstract class cannot have public constructors
         methodScope.raiseError(errIllegalConstructorAbstract, node);
      }
      else node.setKey(SyntaxKey::Constructor);

      methodScope.info.hints |= (ref_t)MethodHint::Normal;
      methodScope.info.outputRef = methodScope.getClassRef();
      if (test(methodScope.getClassFlags(), elTemplatebased))
         methodScope.info.outputRef = mapAsWeakReference(methodScope.moduleScope, methodScope.info.outputRef);
   }
   else if (methodScope.checkHint(MethodHint::Predefined)) {
      node.setKey(SyntaxKey::PredefinedMethod);
   }
   else methodScope.info.hints |= (ref_t)MethodHint::Normal;

   if (methodScope.info.outputRef) {
      addTypeInfo(methodScope, node, SyntaxKey::OutputInfo, mapOutputType(methodScope.info));
   }

   if (methodScope.info.nillableArgs && !node.existChild(SyntaxKey::NillableInfo))
      node.appendChild(SyntaxKey::NillableInfo, methodScope.info.nillableArgs);

   if (methodScope.info.hints)
      node.appendChild(SyntaxKey::Hints, methodScope.info.hints);

   if (methodScope.info.extra_hints)
      node.appendChild(SyntaxKey::ExtraHints, methodScope.info.extra_hints);

   if (methodScope.checkHint(MethodHint::Yieldable) && yieldMethodNotAllowed) {
      // raise an error if the method must be static
      methodScope.raiseError(errIllegalMethod, node);
   }
}

void Compiler::inheritStaticMethods(ClassScope& scope, SyntaxNode classNode)
{
   // inject the inherited sealed static methods
   for (auto it = scope.info.attributes.start(); !it.eof(); ++it) {
      auto key = it.key();

      if (key.value2 == ClassAttribute::SealedStatic) {
         auto methodInfo = scope.info.methods.get(key.value1);
         if (methodInfo.inherited)
            injectStrongRedirectMethod(scope, classNode, SyntaxKey::StaticMethod, *it, key.value1, key.value1, methodInfo.outputRef);
      }
   }

   // save the newly declared static methods
   for (auto it = scope.info.methods.start(); !it.eof(); ++it) {
      decltype(auto) methodInfo = *it;
      mssg_t key = it.key();

      if (!methodInfo.inherited && MethodInfo::checkType(methodInfo, MethodHint::Sealed) &&
         MethodScope::checkHint(methodInfo, MethodHint::Static))
      {
         scope.info.attributes.add({ key, ClassAttribute::SealedStatic }, scope.reference);
      }
   }
}

bool Compiler :: evalCondStatement(Scope& scope, SyntaxNode& node)
{
   MetaScope metaScope(&scope, Scope::ScopeLevel::Namespace);

   ObjectInfo retVal = evalExpression(metaScope, node.firstChild());

   return (retVal.typeInfo.typeRef == V_FLAG && retVal.extra == -1);
}

void Compiler :: skipCondStatement(SyntaxNode& node)
{
   node.setKey(SyntaxKey::Idle);

   int level = 0;
   while (node != SyntaxKey::None) {
      node = node.nextNode();

      if (node == SyntaxKey::None) {
         break;
      }
      if (node == SyntaxKey::CondStatement) {
         level++;
         node.setKey(SyntaxKey::Idle);
      }
      else if (node == SyntaxKey::ElseIfCondStatement && level == 0) {
         break;
      }
      else if (node == SyntaxKey::ElseCondStatement && level == 0) {
         node = node.nextNode();
         break;
      }
      else if (node != SyntaxKey::EndCondStatement || level > 0) {
         if (node == SyntaxKey::EndCondStatement)
            level--;

         node.setKey(SyntaxKey::Idle);
      }
      else break;
   }
}

void Compiler::declareFieldMetaInfos(ClassScope& scope, SyntaxNode node)
{
   SyntaxNode current = node.firstChild();
   while (current != SyntaxKey::None) {
      if (current == SyntaxKey::Field) {
         IdentifierString fieldName(current.findChild(SyntaxKey::Name).firstChild(SyntaxKey::TerminalMask).identifier());

         FieldScope fieldScope(&scope, *fieldName);

         declareFieldMetaInfo(fieldScope, current);
      }

      current = current.nextNode();
   }
}

void Compiler::importExtensions(NamespaceScope& ns, ustr_t importedNs)
{
   ReferenceName sectionName(importedNs, EXTENSION_SECTION);

   auto sectionInfo = ns.moduleScope->getSection(*sectionName, mskMetaExtensionRef, true);
   if (sectionInfo.module) {
      _logic->readExtMessageEntry(sectionInfo.module, sectionInfo.section, ns.extensions, ns.extensionTemplates, ns.moduleScope);
   }
}

void Compiler::loadExtensions(NamespaceScope& ns, bool internalOne)
{
   IdentifierString fullName(ns.module->name());
   if (internalOne)
      // HOTFIX : to exclude the tailing quote symbol
      fullName.append(PRIVATE_PREFIX_NS, getlength(PRIVATE_PREFIX_NS) - 1);

   if (!ns.nsName.empty()) {
      fullName.append("'");
      fullName.append(*ns.nsName);
   }
   importExtensions(ns, *fullName);
}

void Compiler::copyParentNamespaceExtensions(NamespaceScope& source, NamespaceScope& target)
{
   for (auto it = source.extensions.start(); !it.eof(); it++) {
      decltype(auto) ext = *it;

      target.extensions.add(it.key(), { ext.value1, ext.value2 });
   }
}

ObjectInfo Compiler::evalExprValueOperation(Interpreter& interpreter, Scope& scope, SyntaxNode node, bool ignoreErrors)
{
   EAttrs mode;

   SyntaxNode lnode = node.firstChild(SyntaxKey::DeclarationMask);
   while (lnode == SyntaxKey::Expression)
      lnode = lnode.firstChild();

   while (lnode == SyntaxKey::Attribute) {
      if (!_logic->validateExpressionAttribute(lnode.arg.reference, mode))
         scope.raiseError(errInvalidHint, lnode);

      lnode = lnode.nextNode();
   }

   if (lnode == SyntaxKey::KeyValueExpression) {
      return evalExpression(interpreter, scope, lnode.findChild(SyntaxKey::Expression), {}, ignoreErrors);
   }
   else if (lnode == SyntaxKey::Object) {
      SyntaxNode terminalNode = lnode.firstChild(SyntaxKey::TerminalMask);

      return mapTerminal(scope, terminalNode, {}, mode.attrs);
   }

   if (!ignoreErrors) {
      scope.raiseError(errCannotEval, node);
   }
   return {};
}

ObjectInfo Compiler::evalSizeOperation(Interpreter& interpreter, Scope& scope, SyntaxNode node, bool ignoreErrors, bool metaMode)
{
   SyntaxNode lnode = node.firstChild(SyntaxKey::DeclarationMask);

   ObjectInfo loperand = evalExpression(interpreter, scope, lnode, {}, ignoreErrors);
   SizeInfo sizeInfo = {};
   switch (loperand.kind) {
      case ObjectKind::LocalAddress:
      case ObjectKind::ParamAddress:
      {
         ref_t sourceRef = resolveStrongType(scope, loperand.typeInfo);
         sizeInfo = _logic->defineStructSize(*scope.moduleScope, sourceRef);

         break;
      }
      case ObjectKind::Class:
      case ObjectKind::Symbol:
         sizeInfo = _logic->defineStructSize(*scope.moduleScope, loperand.reference);
         break;
      default:
         break;
   }

   if (sizeInfo.size > 0 || metaMode)
      return { ObjectKind::IntLiteral, { V_INT32 }, ::mapIntConstant(scope.moduleScope, sizeInfo.size), sizeInfo.size };

   if (!ignoreErrors) {
      scope.raiseError(errCannotEval, node);
   }
   return {};
}

ObjectInfo Compiler :: evalBoolOperation(Interpreter& interpreter, Scope& scope, SyntaxNode node, ref_t operator_id, bool ignoreErrors)
{
   SyntaxNode lnode = node.firstChild(SyntaxKey::DeclarationMask);
   SyntaxNode rnode = lnode.nextNode(SyntaxKey::DeclarationMask);

   ObjectInfo retVal = {};

   ArgumentsInfo arguments;
   arguments.add(evalExpression(interpreter, scope, lnode, {}, ignoreErrors));
   arguments.add(evalExpression(interpreter, scope, rnode, {}, ignoreErrors));

   if (!interpreter.evalBoolOp(operator_id, arguments, retVal)) {
      if (!ignoreErrors) {
         scope.raiseError(errCannotEval, node);
      }
      else return {};
   }

   return retVal;
}

ObjectInfo Compiler :: evalOperation(Interpreter& interpreter, Scope& scope,
   ObjectInfo loperand, ObjectInfo roperand, ObjectInfo ioperand, ref_t operator_id, ref_t argCount)
{
   ArgumentsInfo arguments;
   ref_t         argumentRefs[3] = {};
   argumentRefs[0] = loperand.typeInfo.typeRef;
   arguments.add(loperand);

   if (argCount >= 2) {
      argumentRefs[1] = roperand.typeInfo.typeRef;
      arguments.add(roperand);
   }

   if (argCount == 3) {
      argumentRefs[2] = ioperand.typeInfo.typeRef;
      arguments.add(ioperand);
   }

   ref_t outputRef = 0;
   BuildKey opKey = _logic->resolveOp(*scope.moduleScope, operator_id, false, argumentRefs, argCount, outputRef);

   ObjectInfo retVal = loperand;
   if (!interpreter.eval(opKey, operator_id, arguments, retVal)) {
      return {};
   }

   return retVal;
}

ObjectInfo Compiler::evalOperation(Interpreter& interpreter, Scope& scope, SyntaxNode node, ref_t operator_id, bool ignoreErrors)
{
   ObjectInfo loperand = {};
   ObjectInfo roperand = {};
   ObjectInfo ioperand = {};
   ref_t argCount = 1;

   SyntaxNode lnode = node.firstChild(SyntaxKey::DeclarationMask);
   SyntaxNode rnode = lnode.nextNode(SyntaxKey::DeclarationMask);
   if (lnode == SyntaxKey::IndexerOperation && operator_id == SET_OPERATOR_ID) {
      SyntaxNode sublnode = lnode.firstChild(SyntaxKey::DeclarationMask);
      SyntaxNode subrnode = sublnode.nextNode(SyntaxKey::DeclarationMask);

      loperand = evalExpression(interpreter, scope, sublnode, {}, ignoreErrors);
      ioperand = evalExpression(interpreter, scope, subrnode, {}, ignoreErrors);
      roperand = evalExpression(interpreter, scope, rnode, {}, ignoreErrors);

      if (operator_id == SET_OPERATOR_ID) {
         operator_id = SET_INDEXER_OPERATOR_ID;
      }
      else if (!ignoreErrors) {
         scope.raiseError(errCannotEval, node);
      }
      else return {};

      argCount = 3;
   }
   else {
      loperand = evalExpression(interpreter, scope, lnode, {}, ignoreErrors);
      if (rnode != SyntaxKey::None) {
         argCount = 2;
         roperand = evalExpression(interpreter, scope, rnode, {}, ignoreErrors);
      }
   }

   ObjectInfo retVal = evalOperation(interpreter, scope, loperand, roperand, ioperand, operator_id, argCount);
   if (retVal.kind == ObjectKind::Unknown && !ignoreErrors)
      scope.raiseError(errCannotEval, node);

   return retVal;
}

ObjectInfo Compiler::evalObject(/*Interpreter& interpreter, */Scope& scope, SyntaxNode node, ExpressionAttribute exprMode)
{
   EAttrs mode = ExpressionAttribute::Meta | exprMode;

   return mapObject(scope, node, mode);
}

ObjectInfo Compiler::evalGetter(/*Interpreter& interpreter, */Scope& scope, SyntaxNode node/*, bool ignoreErrors*/)
{
   // HOTFIX : getter is partially evaluated to be used with $name operator
   SyntaxNode nameNode = node.findChild(SyntaxKey::Object).findChild(SyntaxKey::identifier);
   assert(nameNode.key == SyntaxKey::identifier);

   ref_t nameRef = scope.module->mapConstant(nameNode.identifier());

   return { ObjectKind::ConstGetter, V_GETTER, 0, nameRef };
}

ObjectInfo Compiler::evalPropertyOperation(Interpreter& interpreter, Scope& scope, SyntaxNode node, bool ignoreErrors)
{
   SyntaxNode lnode = node.firstChild();

   ObjectInfo loperand = evalExpression(interpreter, scope, lnode, {}, ignoreErrors);
   mssg_t message = mapMessage(scope, node.findChild(SyntaxKey::Message), true, false, false);

   switch (loperand.kind) {
      case ObjectKind::Class:
      {
         CheckMethodResult result = {};
         bool found = MessagingLogic::resolveCallType(*scope.moduleScope, resolveStrongType(scope,
            loperand.typeInfo), message, result);
         if (found && result.constRef) {
            NamespaceScope* nsScope = Scope::getScope<NamespaceScope>(scope, Scope::ScopeLevel::Namespace);

            return nsScope->defineObjectInfo(result.constRef, EAttr::None, true);
         }
         break;
      }
      default:
         if (ignoreErrors) {
            return {};
         }
         else scope.raiseError(errCannotEval, node);
         break;
   }

   if (!ignoreErrors)
      scope.raiseError(errCannotEval, node);

   return {};
}

ObjectInfo Compiler::evalCollection(Interpreter& interpreter, Scope& scope, SyntaxNode node, TypeInfo targetInfo, bool anonymousOne, bool ignoreErrors)
{
   SyntaxNode current = node.firstChild();

   ref_t collectionTypeRef = 0;
   ref_t elementTypeRef = 0;
   bool numericOne = false;

   if (!anonymousOne) {
      ObjectInfo objectInfo = evalObject(/*interpreter, */scope, current, EAttr::ProbeMode);
      if (objectInfo.kind != ObjectKind::Class)
         scope.raiseError(errInvalidOperation, node);

      if (objectInfo.typeInfo.typeRef == V_AUTO && targetInfo.typeRef)
         objectInfo.typeInfo = targetInfo;

      // NOTE : only const array type can be saved as a constant
      if (!objectInfo.typeInfo.constant)
         return {};

      current = current.nextNode();

      collectionTypeRef = resolveStrongType(scope, objectInfo.typeInfo);

      ClassInfo collectionInfo;
      if (!_logic->defineClassInfo(*scope.moduleScope, collectionInfo, collectionTypeRef, false, true))
         scope.raiseError(errInvalidOperation, node);

      if (!test(collectionInfo.header.flags, elDynamicRole))
         scope.raiseError(errInvalidOperation, node);

      // if the array was already created
      if (node.arg.reference)
         return { ObjectKind::ConstArray, { collectionTypeRef }, node.arg.reference };

      decltype(auto) fieldInfo = *(collectionInfo.fields.start());
      elementTypeRef = resolveStrongType(scope, { fieldInfo.typeInfo.elementRef });
      numericOne = _logic->isNumericType(*scope.moduleScope, elementTypeRef);
   }
   else collectionTypeRef = resolveStrongType(scope, targetInfo);

   ArgumentsInfo arguments;
   while (current != SyntaxKey::None) {
      if (current == SyntaxKey::Expression) {
         auto argInfo = evalExpression(interpreter, scope, current, {}, ignoreErrors);

         argInfo.typeInfo.typeRef = resolveStrongType(scope, argInfo.typeInfo);

         //ref_t typeRef = argInfo.typeInfo.typeRef;
         if (argInfo.kind == ObjectKind::IntLiteral && numericOne) {
            // HOTFIX : convert int literal in place
            argInfo = convertIntLiteral(scope, node, argInfo, elementTypeRef);
         }

         if (!isConstant(argInfo.kind)
            || (elementTypeRef && !_logic->isCompatible(*scope.moduleScope, { elementTypeRef }, argInfo.typeInfo, CompatibleMode::IgnoreNils)))
         {
            return {};
         }

         arguments.add(argInfo);
      }

      current = current.nextNode();
   }

   ref_t nestedRef = node.arg.reference;
   if (!nestedRef) {
      nestedRef = mapConstantReference(scope);
      if (!nestedRef)
         nestedRef = scope.moduleScope->mapAnonymous();

      node.setArgumentReference(nestedRef);
   }

   int size = 0;
   bool byValue = _logic->isEmbeddableArray(*scope.moduleScope, collectionTypeRef);
   if (byValue)
      size = _logic->defineStructSize(*scope.moduleScope, elementTypeRef).size;

   return interpreter.createConstCollection(nestedRef, collectionTypeRef, arguments, byValue, size);
}

SyntaxNode Compiler :: evalSwitch(Interpreter& interpreter, Scope& scope, SyntaxNode current, ObjectInfo loperand)
{
   while (current != SyntaxKey::None) {
      switch (current.key) {
         case SyntaxKey::SwitchValue:
         {
            SyntaxNode optionNode = current.firstChild();

            int operator_id = EQUAL_OPERATOR_ID;
            ObjectInfo roperand = evalExpression(interpreter, scope, optionNode, {});

            ObjectInfo retVal = evalOperation(interpreter, scope, loperand, roperand, {}, operator_id, 2);
            if (roperand.kind == ObjectKind::Unknown || retVal.kind == ObjectKind::Unknown)
               return {};

            if (retVal.kind == ObjectKind::Singleton && retVal.typeInfo.typeRef == V_FLAG && retVal.extra == -1) {
               return current.nextNode();
            }
            current = current.nextNode();
            break;
         }
         case SyntaxKey::SwitchCode:
            return current;
         case SyntaxKey::Expression:
            return current;
         default:
            assert(false);
            break;
      }

      current = current.nextNode();
   }

   return {};
}

ObjectInfo Compiler::evalExpression(Interpreter& interpreter, Scope& scope, SyntaxNode node, TypeInfo targetInfo, bool ignoreErrors, bool resolveMode)
{
   ObjectInfo retVal = {};

   switch (node.key) {
      case SyntaxKey::Expression:
         retVal = evalExpression(interpreter, scope, node.firstChild(SyntaxKey::DeclarationMask), targetInfo, ignoreErrors, resolveMode);
         break;
      case SyntaxKey::AndOperation:
      case SyntaxKey::OrOperation:
      case SyntaxKey::XorOperation:
         retVal = evalBoolOperation(interpreter, scope, node, (int)node.key - OPERATOR_MAKS, ignoreErrors);
         break;
      case SyntaxKey::AssignOperation:
      case SyntaxKey::AddOperation:
      case SyntaxKey::SubOperation:
      case SyntaxKey::MulOperation:
      case SyntaxKey::DivOperation:
      case SyntaxKey::BAndOperation:
      case SyntaxKey::BOrOperation:
      case SyntaxKey::BXorOperation:
      case SyntaxKey::ShlOperation:
      case SyntaxKey::ShrOperation:
      case SyntaxKey::AddAssignOperation:
      case SyntaxKey::NameOperation:
      case SyntaxKey::ReferOperation:
      case SyntaxKey::IndexerOperation:
      case SyntaxKey::GreaterOperation:
      case SyntaxKey::NotGreaterOperation:
      case SyntaxKey::EqualOperation:
      case SyntaxKey::NotEqualOperation:
      case SyntaxKey::LessOperation:
      case SyntaxKey::NotLessOperation:
         retVal = evalOperation(interpreter, scope, node, (int)node.key - OPERATOR_MAKS, ignoreErrors);
         break;
      case SyntaxKey::MetaPropOperation:
         retVal = evalOperation(interpreter, scope, node, META_PROPERTY_OPERATOR_ID, ignoreErrors);
         break;
      case SyntaxKey::ExprValOperation:
         retVal = evalExprValueOperation(interpreter, scope, node, ignoreErrors);
         break;
      case SyntaxKey::SizeOperation:
         retVal = evalSizeOperation(interpreter, scope, node, ignoreErrors, true);
         break;
      case SyntaxKey::Object:
         retVal = evalObject(/*interpreter, */scope, node);
         if (!ignoreErrors && retVal.kind == ObjectKind::Unknown) {
            scope.raiseError(errCannotEval, node);
         }
         break;
      case SyntaxKey::PropertyOperation:
         retVal = evalPropertyOperation(interpreter, scope, node, ignoreErrors);
         break;
      case SyntaxKey::CollectionExpression:
         retVal = evalCollection(interpreter, scope, node, targetInfo, false, ignoreErrors);
         break;
      case SyntaxKey::NewArrayOperation:
         retVal = evalCollection(interpreter, scope, node, targetInfo, true, ignoreErrors);
         break;
      case SyntaxKey::PrimitiveCollection:
         retVal = evalCollection(interpreter, scope, node, {}, true, ignoreErrors);
         break;
      case SyntaxKey::NestedBlock:
      {
         MetaExpression metaExpr(this, &scope, &interpreter);
         retVal = metaExpr.generateNestedConstant(node, ignoreErrors,
            scope.moduleScope->mapAnonymous("const"));
         break;
      }
      case SyntaxKey::KeyValueExpression:
      {
         retVal = evalGetter(/*interpreter, */scope, node/*, ignoreErrors*/);
         break;
      }
      default:
         if (ignoreErrors) {
            return {};
         }
         else scope.raiseError(errCannotEval, node);
         break;
   }

   if (resolveMode) {
      switch (retVal.kind) {
         case ObjectKind::SelfName:
         {
            ClassScope* classScope = Scope::getScope<ClassScope>(scope, Scope::ScopeLevel::Class);
            if (classScope != nullptr) {
               ustr_t name = scope.module->resolveReference(classScope->reference);

               retVal = interpreter.mapStringConstant(name);
            }
            break;
         }
         case ObjectKind::SymbolName:
         {
            SymbolScope* symbolScope = Scope::getScope<SymbolScope>(scope, Scope::ScopeLevel::Symbol);
            if (symbolScope != nullptr) {
               ustr_t name = scope.module->resolveReference(symbolScope->reference);

               retVal = interpreter.mapStringConstant(name);
            }
            break;
         }
         case ObjectKind::MethodName:
         {
            MethodScope* methodScope = Scope::getScope<MethodScope>(scope, Scope::ScopeLevel::Method);
            if (methodScope) {
               IdentifierString methodName;
               ByteCodeUtil::resolveMessageName(methodName, scope.module, methodScope->message);

               retVal = interpreter.mapStringConstant(*methodName);
            }
            else retVal = {};
            break;
         }
         case ObjectKind::FieldName:
            retVal.kind = ObjectKind::StringLiteral;
            break;
         default:
            break;
      }
   }

   return retVal;
}

void Compiler :: evalStatement(MetaScope& scope, SyntaxNode node)
{
   Interpreter interpreter(scope.moduleScope, _logic);

   ObjectInfo retVal = evalExpression(interpreter, scope, node.findChild(SyntaxKey::Expression), {});
   if (retVal.kind == ObjectKind::Unknown)
      scope.raiseError(errCannotEval, node);
}

ObjectInfo Compiler :: evalExpression(MetaScope& scope, SyntaxNode node)
{
   Interpreter interpreter(scope.moduleScope, _logic);

   ObjectInfo retVal = evalExpression(interpreter, scope, node, {});
   if (retVal.kind == ObjectKind::Unknown)
      scope.raiseError(errCannotEval, node);

   return retVal;
}

static inline bool hasToBePresaved(ObjectInfo retVal)
{
   return retVal.kind == ObjectKind::Object || retVal.kind == ObjectKind::Extern || retVal.kind == ObjectKind::FloatExtern
      || retVal.kind == ObjectKind::Symbol;
}

static inline void createObject(BuildTreeWriter& writer, ClassInfo& info, ref_t reference)
{
   if (test(info.header.flags, elStructureRole)) {
      writer.newNode(BuildKey::CreatingStruct, info.size);
   }
   else {
      writer.newNode(BuildKey::CreatingClass, info.fields.count());
   }

   writer.appendNode(BuildKey::Type, reference);
   writer.closeNode();

   if (!test(info.header.flags, elStructureRole) && info.fields.count() != 0) {
      writer.appendNode(BuildKey::FillOp, info.fields.count());
   }
}

static inline void fillObject(BuildTreeWriter& writer, ClassInfo& info, int ptrSize)
{
   // NOTE : for simplicity FillOp is used
   switch (ptrSize) {
      case 4:
         writer.appendNode(BuildKey::FillOp, align(info.size, 4) >> 2);
         break;
      case 8:
         writer.appendNode(BuildKey::FillOp, align(info.size, 8) >> 3);
         break;
      default:
         assert(false);
         break;
   }
}

static inline void copyObjectToAcc(BuildTreeWriter& writer, ClassInfo& info, int offset)
{
   if (test(info.header.flags, elStructureRole)) {
      // NOTE : the target must be a stack allocated variable for size < 4
      writer.newNode(BuildKey::CopyingToAcc, offset);
      writer.appendNode(BuildKey::Size, info.size);
   }
   else writer.newNode(BuildKey::FieldAssigning, 0);

   writer.closeNode();
}

// NOTE : index should contain the size
static inline void copyArray(BuildTreeWriter& writer, int size)
{
   writer.newNode(BuildKey::CopyingArr);
   writer.appendNode(BuildKey::Size, size);
   writer.closeNode();
}

static inline bool isBoxingRequired(ObjectInfo info, bool allowByRefParam)
{
   switch (info.kind) {
      case ObjectKind::LocalAddress:
      case ObjectKind::TempLocalAddress:
      case ObjectKind::ParamAddress:
      case ObjectKind::ByRefParamAddress:
      case ObjectKind::OutParamAddress:
      case ObjectKind::SelfBoxableLocal:
      case ObjectKind::FieldAddress:
         return true;
      case ObjectKind::ParamReference:
         if (!allowByRefParam)
            return true;
      default:
         return false;
   }
}

ObjectInfo Compiler :: defineEncapseSource(ObjectInfo info)
{
   if (info.kind == ObjectKind::EncapseFieldAddress && info.mode == TargetMode::StackAllocated) {
      return { ObjectKind::LocalAddress, info.typeInfo, info.extra};
   }
   else return { ObjectKind::Local, info.typeInfo, info.extra };
}

int Compiler::defineFieldSize(Scope& scope, ObjectInfo info)
{
   int size = 0;

   ClassScope* classScope = Scope::getScope<ClassScope>(scope, Scope::ScopeLevel::Class);
   auto f_it = classScope->info.fields.start();
   while (!f_it.eof()) {
      decltype(auto) fieldInfo = *f_it;
      if (fieldInfo.offset == (int)info.reference)
         break;

      ++f_it;
   }

   ++f_it;
   if (!f_it.eof()) {
      decltype(auto) nextFieldInfo = *f_it;
      size = nextFieldInfo.offset - info.reference;
   }
   else size = classScope->info.size - info.reference;

   return size;
}

ref_t Compiler::resolveStrongType(Scope& scope, TypeInfo typeInfo, bool declarationMode)
{
   if (typeInfo.isPrimitive()) {
      if (typeInfo.typeRef == V_AUTO) {
         return typeInfo.typeRef;
      }
      else return resolvePrimitiveType(*scope.moduleScope, typeInfo, declarationMode);
   }
   else return typeInfo.typeRef;
}

TypeInfo Compiler::resolveStrongTypeInfo(Scope& scope, TypeInfo typeInfo, bool declarationMode)
{
   if (typeInfo.isPrimitive()) {
      if (typeInfo.typeRef == V_AUTO) {
         return typeInfo;
      }
      else return resolvePrimitiveType(*scope.moduleScope, typeInfo, declarationMode);
   }
   else return typeInfo;
}

ref_t Compiler::retrieveType(Scope& scope, ObjectInfo info)
{
   if (info.typeInfo.isPrimitive() && info.typeInfo.elementRef) {
      return resolveStrongType(scope, info.typeInfo);
   }
   else return info.typeInfo.typeRef;
}

ref_t Compiler :: resolvePrimitiveType(ModuleScopeBase& moduleScope, TypeInfo typeInfo,
   bool declarationMode)
{
   switch (typeInfo.typeRef) {
      case V_UINT8:
         return moduleScope.buildins.uint8Reference;
      case V_INT8:
         return moduleScope.buildins.int8Reference;
      case V_INT16:
         return moduleScope.buildins.shortReference;
      case V_UINT16:
         return moduleScope.buildins.ushortReference;
      case V_INT32:
         return moduleScope.buildins.intReference;
      case V_INT64:
         return moduleScope.buildins.longReference;
      case V_FLOAT64:
         return moduleScope.buildins.realReference;
      case V_FLOAT32:
         return moduleScope.buildins.floatReference;
      case V_UINT32:
         return moduleScope.buildins.uintReference;
      case V_STRING:
         return moduleScope.buildins.literalReference;
      case V_WIDESTRING:
         return moduleScope.buildins.wideReference;
      case V_MESSAGE:
         return moduleScope.buildins.messageReference;
      case V_MESSAGENAME:
         return moduleScope.buildins.messageNameReference;
      case V_EXTMESSAGE64:
      case V_EXTMESSAGE128:
         return moduleScope.buildins.extMessageReference;
      case V_FLAG:
         return moduleScope.branchingInfo.typeRef;
      case V_WRAPPER:
         return resolveWrapperTemplate(moduleScope, typeInfo.elementRef, typeInfo.nillableElement, declarationMode);
      case V_OUTWRAPPER:
         return resolveOutWrapperTemplate(moduleScope, typeInfo.elementRef, typeInfo.nillableElement, declarationMode);
      case V_UINT8ARRAY:
      case V_INT8ARRAY:
      case V_INT16ARRAY:
      case V_INT32ARRAY:
      case V_FLOAT64ARRAY:
      case V_FLOAT32ARRAY:
      case V_BINARYARRAY:
         return resolveArrayTemplate(moduleScope, typeInfo.elementRef, typeInfo.nillableElement, declarationMode, typeInfo.constant);
      //case V_NULLABLE:
         //   return resolveNullableTemplate(moduleScope, ns, typeInfo.elementRef, declarationMode);
      case V_NIL:
         return moduleScope.buildins.superReference;
      case V_ARGARRAY:
         return resolveArgArrayTemplate(moduleScope, typeInfo.elementRef, declarationMode);
      case V_OBJARRAY:
         return resolveArrayTemplate(moduleScope, typeInfo.elementRef, typeInfo.nillableElement, declarationMode, typeInfo.constant);
      case V_PTR32:
      case V_PTR64:
      case V_FUNC_PTR32:
      case V_WINAPI_FUNC_PTR32:
      case V_FUNC_PTR64:
         return moduleScope.buildins.pointerReference;
      case V_SYMBOL:
         return moduleScope.buildins.superReference;
      default:
         return 0;
   }
}

static inline bool isFunctionClass(SyntaxNode node)
{
   int counter = 0;

   SyntaxNode current = node.firstChild();
   while (current != SyntaxKey::None) {
      if (current == SyntaxKey::Method) {
         if (counter > 0)
            return false;

         if (!SyntaxTree::ifChildExists(current, SyntaxKey::Attribute, V_FUNCTION))
            return false;

         counter++;
      }

      current = current.nextNode();
   }

   return true;
}

void Compiler :: declareClassAttributes(ClassScope& scope, SyntaxNode node, ref_t& flags, bool& externalOne)
{
   SyntaxNode current = node.firstChild();
   while (current != SyntaxKey::None) {
      switch (current.key) {
         case SyntaxKey::Attribute:
            if (!_logic->validateClassAttribute(current.arg.value, flags, scope.visibility, externalOne)) {
               current.setArgumentValue(0); // HOTFIX : to prevent duplicate warnings
               scope.raiseWarning(WARNING_LEVEL_1, wrnInvalidHint, current);
            }
            break;
         case SyntaxKey::Type:
            scope.raiseError(errInvalidSyntax, current);
            break;
         default:
            break;
      }

      current = current.nextNode();
   }

   if (externalOne) {
      // NOTE : validate if it is the external callback
      if (!test(flags, elRole | elSealed | elStateless) || !isFunctionClass(node))
         scope.raiseError(errInvalidSyntax, current);
   }

   // handle the abstract flag
   if (test(scope.info.header.flags, elAbstract)) {
      // clear the interface flag by inheriting
      if (isInterface(scope.info.header.flags & elDebugMask))
         scope.info.header.flags &= ~elDebugMask;

      if (!test(flags, elAbstract)) {
         scope.abstractBasedMode = true;
         scope.info.header.flags &= ~elAbstract;
      }
      else scope.abstractMode = true;
   }
   else scope.abstractMode = test(flags, elAbstract);
}

void Compiler::declareSymbolAttributes(SymbolScope& scope, SyntaxNode node, bool identifierDeclarationMode)
{
   bool constant = false;
   SyntaxNode current = node.firstChild();
   TypeInfo targetInfo = {};
   while (current != SyntaxKey::None) {
      switch (current.key) {
         case SyntaxKey::Attribute:
            if (!_logic->validateSymbolAttribute(current.arg.value, scope.visibility, constant, scope.type)) {
               current.setArgumentValue(0); // HOTFIX : to prevent duplicate warnings
               scope.raiseWarning(WARNING_LEVEL_1, wrnInvalidHint, current);
            }
            break;
         case SyntaxKey::Type:
         case SyntaxKey::ArrayType:
         case SyntaxKey::TemplateType:
            if (!identifierDeclarationMode) {
               TAttr mode = constant ? TAttr::ConstMode : TAttr::None;
               mode = mode | TAttr::DeclarationMode | TAttr::AllowPrimitives;

               targetInfo = resolveStrongTypeAttribute(scope, current, mode);
               if (targetInfo.isPrimitive()) {
                  scope.info.typeRef = resolvePrimitiveType(*scope.moduleScope, targetInfo, true);
               }
               else scope.info.typeRef = targetInfo.typeRef;

               if (targetInfo.nillable)
                  scope.raiseError(errInvalidOperation, node);
            }

            break;
         default:
            break;
      }

      current = current.nextNode();
   }

   if (scope.visibility == Visibility::Public && scope.type != SymbolKind::ExternVar) {
      scope.info.loadableInRuntime = true;
   }

   if (constant && !identifierDeclarationMode) {
      if (scope.type == SymbolKind::ExternVar)
         scope.raiseError(errInvalidOperation, node); // !! currently external variable cannot be constant

      scope.info.symbolType = SymbolType::Constant;
      targetInfo.constant = true;

      Interpreter interpreter(scope.moduleScope, _logic);
      ObjectInfo operand = evalExpression(interpreter, scope, node.findChild(SyntaxKey::GetExpression).firstChild(), targetInfo, true);
      if (operand.kind == ObjectKind::IntLiteral) {
         NamespaceScope* nsScope = Scope::getScope<NamespaceScope>(scope, Scope::ScopeLevel::Namespace);
         nsScope->defineIntConstant(scope.reference, operand.extra);
      }
   }
}

static inline bool isMethodKind(ref_t hint)
{
   return (hint & (ref_t)MethodHint::Mask) != 0;
}

void Compiler :: declareArgumentAttributes(MethodScope& scope, SyntaxNode node, TypeInfo& typeInfo,
   bool declarationMode)
{
   SyntaxNode current = node.firstChild();
   TypeAttributes attributes = { };
   while (current != SyntaxKey::None) {
      switch (current.key) {
         case SyntaxKey::Type:
            // if it is a type attribute
            typeInfo = resolveTypeAttribute(scope, current, attributes, declarationMode ? TAttr::DeclarationMode : TAttr::None);
            break;
         case SyntaxKey::TemplateType:
            // if it is a template type attribute
            typeInfo = resolveTypeAttribute(scope, current, attributes, declarationMode ? TAttr::DeclarationMode : TAttr::None);
            break;
         case SyntaxKey::NullableType:
         case SyntaxKey::ArrayType:
            // if it is a type attribute
            typeInfo = resolveTypeScope(scope, current, attributes, declarationMode ? TAttr::DeclarationMode : TAttr::None);
            break;
         case SyntaxKey::Attribute:
            if (!_logic->validateArgumentAttribute(current.arg.reference, attributes)) {
               if (current.arg.reference == V_TYPEOF) {
                  typeInfo = { scope.getClassRef() };
               }
               else scope.raiseWarning(WARNING_LEVEL_1, wrnInvalidHint, current);
            }               
            break;
         default:
            break;
      }

      current = current.nextNode();
   }
   if (attributes.byRefOne) {
      typeInfo.elementRef = typeInfo.typeRef;
      typeInfo.typeRef = V_WRAPPER;
   }
   else if (attributes.outRefOne) {
      typeInfo.elementRef = typeInfo.typeRef;
      typeInfo.typeRef = V_OUTWRAPPER;
   }
   else if (attributes.variadicOne) {
      if (typeInfo.typeRef != V_ARGARRAY)
         scope.raiseError(errInvalidOperation, node);
   }
}

ref_t Compiler::declareMultiType(Scope& scope, SyntaxNode& current, ref_t elementRef)
{
   ArgumentsInfo items;
   items.add({ ObjectKind::Class, { elementRef }, 0 });

   while (current != SyntaxKey::None) {
      if (current == SyntaxKey::Type) {
         items.add({ ObjectKind::Class, resolveStrongTypeAttribute(scope, current, TAttr::DeclarationMode), 0 });
      }
      else break;

      current = current.nextNode();
   }

   return resolveTupleClass(scope, current, items);
}

/*static inline ref_t resloveWeakSelfReference(ModuleScopeBase* moduleScope, ref_t weakRef, ref_t classRef)
{
   ref_t resolvedRef = moduleScope->resolveWeakTemplateReferenceID(weakRef);

   // HOTFIX : if it is a weak reference to the class - use the strong one
   if (resolvedRef == classRef) {
      return classRef;
   }
   else return weakRef;
}*/

void Compiler::declareMethodAttributes(MethodScope& scope, SyntaxNode node, bool exensionMode)
{
   if (exensionMode)
      scope.info.hints |= (ref_t)MethodHint::Extension;

   SyntaxNode current = node.firstChild();
   bool explicitMode = false;
   while (current != SyntaxKey::None) {
      switch (current.key) {
         case SyntaxKey::Attribute:
         {
            ref_t value = current.arg.reference;

            ref_t hint = 0;
            ref_t extra_hint = 0;
            if (_logic->validateMethodAttribute(value, hint, extra_hint, explicitMode)) {
               if (isMethodKind(hint) && isMethodKind(scope.info.hints)) {
                  // a method kind can be set only once
                  scope.raiseError(errInvalidHint, node);
               }
               else {
                  scope.info.hints |= hint;
                  scope.info.extra_hints |= extra_hint;
               }
            }
            else {
               current.setArgumentReference(0);

               scope.raiseWarning(WARNING_LEVEL_1, wrnInvalidHint, node);
            }
            break;
         }
         case SyntaxKey::Type:
         case SyntaxKey::NullableType:
         case SyntaxKey::ArrayType:
         case SyntaxKey::TemplateType:
            // if it is a type attribute
            if (scope.info.outputRef) {
               scope.info.outputRef = declareMultiType(scope, current, scope.info.outputRef);

               continue;
            }
            else {
               auto typeInfo = resolveStrongTypeAttribute(scope, current, TAttr::DeclarationMode);
               scope.info.outputRef = typeInfo.typeRef;
               if (typeInfo.nillable)
                  scope.info.hints |= (ref_t)MethodHint::Nillable;
            }

            break;
         case SyntaxKey::Name:
         {
            // resolving implicit method attributes
            ref_t attr = scope.moduleScope->attributes.get(current.firstChild(SyntaxKey::TerminalMask).identifier());
            ref_t hint = (ref_t)MethodHint::None;
            if (_logic->validateImplicitMethodAttribute(attr, hint)) {
               scope.info.hints |= hint;
               current.setKey(SyntaxKey::Attribute);
               current.setArgumentReference(attr);
            }
            break;
         }
         default:
            break;
      }

      current = current.nextNode();
   }
}

static inline bool checkTemplateParameter(SyntaxNode node, bool& enumeratingOne)
{
   SyntaxNode current = node.firstChild();
   while (current != SyntaxKey::None) {
      if (current == SyntaxKey::Attribute) {
         if (current.arg.reference == V_VARIADIC && current.nextNode() == SyntaxKey::identifier) {
            enumeratingOne = true;
         }
         else return false;
      }
      else if (current != SyntaxKey::identifier)
         return false;

      current = current.nextNode();
   }

   return true;
}

void Compiler::declareTemplateAttributes(TemplateScope& scope, SyntaxNode node, IdentifierString& postfix)
{
   bool enumeratingOne = false;
   SyntaxNode current = node.firstChild();
   while (current != SyntaxKey::None) {
      switch (current.key) {
         case SyntaxKey::Attribute:
            if (!_logic->validateTemplateAttribute(current.arg.value, scope.visibility, scope.type))
            {
               current.setArgumentValue(0); // HOTFIX : to prevent duplicate warnings
               scope.raiseWarning(WARNING_LEVEL_1, wrnInvalidHint, current);
            }
            break;
         case SyntaxKey::Type:
            scope.raiseError(errInvalidSyntax, current);
            break;
         case SyntaxKey::Postfix:
            postfix.append(':');
            postfix.append(current.firstChild(SyntaxKey::TerminalMask).identifier());
            break;
         case SyntaxKey::ReturnExpression:
            scope.type = TemplateType::Expression;
            break;
         case SyntaxKey::Parameter:
            if (!checkTemplateParameter(current, enumeratingOne))
               scope.raiseError(errInvalidOperation, current);
            break;
         default:
            break;
      }

      current = current.nextNode();
   }

   if (enumeratingOne)
      scope.type = TemplateType::VariadicParameterized;
}

void Compiler::registerTemplateSignature(TemplateScope& scope, SyntaxNode node, IdentifierString& signature)
{
   signature.append(TEMPLATE_PREFIX_NS);

   size_t signIndex = signature.length();

   IdentifierString templateName(node.firstChild(SyntaxKey::TerminalMask).identifier());
   int paramCounter = SyntaxTree::countChild(node, SyntaxKey::TemplateArg);

   templateName.append('#');
   templateName.appendInt(paramCounter);

   NamespaceScope* ns = Scope::getScope<NamespaceScope>(scope, Scope::ScopeLevel::Namespace);
   ref_t ref = ns->resolveImplicitIdentifier(*templateName, false, true);
   if (!ref)
      scope.raiseError(errUnknownClass, node);

   ustr_t refName = scope.module->resolveReference(ref);
   if (isWeakReference(refName))
      signature.append(scope.module->name());

   signature.append(refName);

   SyntaxNode current = node.firstChild();
   while (current != SyntaxKey::None) {
      if (current == SyntaxKey::TemplateArg) {
         SyntaxNode argNode = current.firstChild();

         if (argNode == SyntaxKey::Type) {
            signature.append('&');
            auto classInfo = resolveStrongTypeAttribute(scope, argNode, TAttr::None);
            if (!classInfo.typeRef)
               scope.raiseError(errUnknownClass, current);

            ustr_t className = scope.module->resolveReference(classInfo.typeRef);
            if (isWeakReference(className))
               signature.append(scope.module->name());

            signature.append(className);
         }
         else if (argNode == SyntaxKey::TemplateArgParameter) {
            signature.append('&');
            signature.append('{');
            signature.appendInt(argNode.arg.value);
            signature.append('}');
         }
         else assert(false);
      }

      current = current.nextNode();
   }

   signature.replaceAll('\'', '@', signIndex);
}

inline 

void Compiler::registerExtensionTemplateMethod(TemplateScope& scope, SyntaxNode& node)
{
   IdentifierString messageName;
   pos_t argCount = 1;
   ref_t flags = 0;
   IdentifierString signaturePattern;
   ustr_t extensionName = scope.module->resolveReference(scope.reference);
   if (isWeakReference(extensionName)) {
      signaturePattern.append(scope.module->name());
   }
   signaturePattern.append(extensionName);
   signaturePattern.append('.');

   SyntaxNode current = node.firstChild();
   while (current != SyntaxKey::None) {
      if (current == SyntaxKey::Name) {
         messageName.copy(current.firstChild(SyntaxKey::TerminalMask).identifier());
      }
      else if (current == SyntaxKey::Parameter) {
         argCount++;
         signaturePattern.append('/');
         SyntaxNode typeAttr = current.findChild(SyntaxKey::Type, SyntaxKey::ArrayType, SyntaxKey::TemplateArgParameter, SyntaxKey::TemplateType);
         if (typeAttr == SyntaxKey::ArrayType) {
            SyntaxNode nestedType = typeAttr.findChild(SyntaxKey::ArrayType, SyntaxKey::TemplateArgParameter);
            while (nestedType == SyntaxKey::ArrayType)
               nestedType = nestedType.findChild(SyntaxKey::ArrayType, SyntaxKey::TemplateArgParameter);

            if (nestedType == SyntaxKey::TemplateArgParameter)
               typeAttr = nestedType;
         }

         while (typeAttr == SyntaxKey::ArrayType)
            typeAttr = typeAttr.findChild(SyntaxKey::Type, SyntaxKey::ArrayType, SyntaxKey::TemplateArgParameter, SyntaxKey::TemplateType);

         if (typeAttr == SyntaxKey::TemplateArgParameter) {
            signaturePattern.append('{');
            signaturePattern.appendInt(typeAttr.arg.value);
            signaturePattern.append('}');
         }
         else if (typeAttr == SyntaxKey::TemplateType) {
            registerTemplateSignature(scope, typeAttr, signaturePattern);
         }
         else if (typeAttr != SyntaxKey::None) {
            auto classInfo = resolveStrongTypeAttribute(scope, typeAttr, TAttr::DeclarationMode);

            ustr_t className = scope.module->resolveReference(classInfo.typeRef);
            if (isWeakReference(className))
               signaturePattern.append(scope.module->name());

            signaturePattern.append(className);
         }
         else scope.raiseError(/*errNotApplicable*/errInvalidOperation, current);
      }
      current = current.nextNode();
   }

   mssg_t messageRef = encodeMessage(scope.module->mapAction(*messageName, 0, false), argCount, flags);

   addExtensionTemplateMessage(scope, messageRef, *signaturePattern, false);
}

void Compiler::registerExtensionTemplate(TemplateScope& scope, SyntaxNode& node)
{
   SyntaxNode current = node.firstChild();
   while (current != SyntaxKey::None) {
      if (current == SyntaxKey::Method) {
         registerExtensionTemplateMethod(scope, current);
      }
      current = current.nextNode();
   }
}

void Compiler::saveTemplate(TemplateScope& scope, SyntaxNode& node)
{
   MemoryBase* target = scope.module->mapSection(scope.reference | mskSyntaxTreeRef, false);

   if (node == SyntaxKey::ExtensionTemplate) {
      registerExtensionTemplate(scope, node);
   }

   // HOTFIX : inject the target for nested named extension
   if (scope.nestedMode && !node.existChild(SyntaxKey::Parent)) {
      SyntaxNode parentNode = node.insertNode(SyntaxKey::Parent);

      ClassScope* ownerScope = Scope::getScope<ClassScope>(scope, Scope::ScopeLevel::Class);
      assert(ownerScope != nullptr);

      ustr_t refName = scope.module->resolveReference(ownerScope->reference);
      if (isWeakReference(refName)) {
         IdentifierString fullName(scope.module->name(), refName);

         parentNode.appendChild(SyntaxKey::Type).appendChild(SyntaxKey::globalreference, *fullName);
      }
      else parentNode.appendChild(SyntaxKey::Type).appendChild(SyntaxKey::globalreference, refName);
   }

   SyntaxTree::saveNode(node, target);
}

void Compiler::saveNamespaceInfo(SyntaxNode node, NamespaceScope* nsScope, bool outerMost)
{
   if (outerMost)
      node.appendChild(SyntaxKey::SourcePath, *nsScope->sourcePath);

   IdentifierString nsFullName(nsScope->module->name());
   if (nsScope->nsName.length() > 0) {
      nsFullName.append("'");
      nsFullName.append(*nsScope->nsName);
   }
   node.appendChild(SyntaxKey::Import)
      .appendChild(SyntaxKey::Name)
      .appendChild(SyntaxKey::reference, *nsFullName);

   for (auto it = nsScope->importedNs.start(); !it.eof(); ++it) {
      node.appendChild(SyntaxKey::Import)
         .appendChild(SyntaxKey::Name)
         .appendChild(SyntaxKey::reference, *it);
   }

   if (nsScope->parent)
      saveNamespaceInfo(node, (NamespaceScope*)nsScope->parent, false);
}

void Compiler::declareTemplate(TemplateScope& scope, SyntaxNode& node)
{
   switch (scope.type) {
      case TemplateType::Class:
      case TemplateType::VariadicParameterized:
      case TemplateType::InlineProperty:
      case TemplateType::InlineMethod:
      case TemplateType::ClassBlock:
      {
         // COMPILER MAGIC : inject imported namespaces & source path
         NamespaceScope* nsScope = Scope::getScope<NamespaceScope>(scope, Scope::ScopeLevel::Namespace);

         saveNamespaceInfo(node, nsScope, true);
         break;
      }
      case TemplateType::Inline:
      case TemplateType::Statement:
      case TemplateType::Expression:
         break;
      default:
         scope.raiseError(errInvalidSyntax, node);
         break;
   }

   saveTemplate(scope, node);

   node.setKey(SyntaxKey::Idle);
}

void Compiler::declareTemplateCode(TemplateScope& scope, SyntaxNode& node)
{
   IdentifierString prefix;
   IdentifierString postfix;
   declareTemplateAttributes(scope, node, postfix);
   if (scope.type == TemplateType::None)
      scope.type = TemplateType::Statement;

   int argCount = SyntaxTree::countChild(node, SyntaxKey::TemplateArg);
   int paramCount = SyntaxTree::countChild(node, SyntaxKey::Parameter);

   switch (scope.type) {
      case TemplateType::Inline:
         prefix.append(INLINE_PREFIX);
         if (argCount > 0)
            scope.raiseError(errInvalidSyntax, node);
         break;
      case TemplateType::ClassBlock:
         prefix.append(CLASSBLOCK_PREFIX);
         if (argCount > 0)
            scope.raiseError(errInvalidSyntax, node);
         break;
      case TemplateType::Statement:
         postfix.append('#');
         postfix.appendInt(argCount);
         break;
      case TemplateType::Expression:
         prefix.append(INLINEEXPR_PREFIX);
         postfix.append('#');
         postfix.appendInt(argCount);
         break;
      default:
         break;
   }

   postfix.append('#');
   postfix.appendInt(paramCount);

   SyntaxNode name = node.findChild(SyntaxKey::Name);
   if (name.nextNode() == SyntaxKey::ComplexName) {
      SyntaxNode secondName = name.nextNode();
      size_t index = 0;
      while (secondName == SyntaxKey::ComplexName) {
         postfix.insert(secondName.firstChild().identifier(), index);
         postfix.insert(":", index);

         index += secondName.firstChild().identifier().length() + 1;

         secondName = secondName.nextNode();
      }
   }

   scope.reference = mapNewTerminal(scope, *prefix, name, *postfix, scope.visibility);
   if (scope.module->mapSection(scope.reference | mskSyntaxTreeRef, true))
      scope.raiseError(errDuplicatedDictionary, name.firstChild(SyntaxKey::TerminalMask));

   declareMetaInfo(scope, node);
   declareTemplate(scope, node);
}

void Compiler::declareTemplateClass(TemplateScope& scope, SyntaxNode& node)
{
   scope.type = TemplateType::Class;

   IdentifierString postfix;
   declareTemplateAttributes(scope, node, postfix);

   int argCount = SyntaxTree::countChild(node, SyntaxKey::TemplateArg);
   int paramCount = SyntaxTree::countChild(node, SyntaxKey::Parameter);

   postfix.append('#');
   postfix.appendInt(argCount);

   if (SyntaxTree::ifChildExists(node, SyntaxKey::Attribute, V_WEAK))
      postfix.append(WEAK_POSTFIX);

   IdentifierString prefix;
   if (scope.nestedMode)
      prefix.copy(scope.nestedPrefix);

   switch (scope.type) {
      case TemplateType::InlineProperty:
         prefix.append(INLINE_PROPERTY_PREFIX);
         break;
      case TemplateType::InlineMethod:
         prefix.append(INLINE_METHOD_PREFIX);
         break;
      case TemplateType::ClassBlock:
         prefix.append(CLASSBLOCK_PREFIX);
         postfix.clear();
         break;
      case TemplateType::Class:
         if (paramCount > 0) {
            postfix.append("##");
            postfix.appendInt(paramCount);
         }
         break;
      case TemplateType::VariadicParameterized:
         // !! temporally only one parameter is allowed
         if (paramCount != 1)
            scope.raiseError(errInvalidOperation, node);

         postfix.append("##");
         postfix.appendInt(paramCount);
         postfix.append("#");
         break;
      default:
         break;
   }

   SyntaxNode name = node.findChild(SyntaxKey::Name);
   scope.reference = mapNewTerminal(scope, *prefix, name, *postfix, scope.visibility);
   if (scope.module->mapSection(scope.reference | mskSyntaxTreeRef, true))
      scope.raiseError(errDuplicatedDictionary, name.firstChild(SyntaxKey::TerminalMask));

   declareTemplate(scope, node);
}

void Compiler::declareDictionaryAttributes(Scope& scope, SyntaxNode node, TypeInfo& typeInfo, bool& superMode)
{
   SyntaxNode current = node.firstChild();
   while (current != SyntaxKey::None) {
      if (current == SyntaxKey::Attribute) {
         if (!_logic->validateDictionaryAttribute(current.arg.value, typeInfo, superMode)) {
            current.setArgumentValue(0); // HOTFIX : to prevent duplicate warnings
            scope.raiseWarning(WARNING_LEVEL_1, wrnInvalidHint, current);
         }
      }
      else if (current == SyntaxKey::Type) {
         TypeAttributes typeAttributes = {};
         TypeInfo dictTypeInfo = resolveTypeAttribute(scope, current, typeAttributes, TAttr::DeclarationMode);
         if (!typeAttributes.isNonempty() && _logic->isCompatible(*scope.moduleScope, dictTypeInfo, { V_STRING }, CompatibleMode::IgnoreNils)) {
            typeInfo.typeRef = V_DICTIONARY;
            typeInfo.elementRef = V_STRING;
         }
         else scope.raiseError(errInvalidHint, current);
      }

      current = current.nextNode();
   }
}

void Compiler::declareExpressionAttributes(Scope& scope, SyntaxNode node, TypeInfo& typeInfo, ExpressionAttributes& mode)
{
   SyntaxNode current = node.firstChild();
   while (current != SyntaxKey::None) {
      switch (current.key) {
         case SyntaxKey::Attribute:
            if (!_logic->validateExpressionAttribute(current.arg.reference, mode))
               scope.raiseError(errInvalidHint, current);

            if (current.arg.reference == V_AUTO)
               typeInfo = { V_AUTO };

            break;
         case SyntaxKey::Type:
         case SyntaxKey::TemplateType:
         case SyntaxKey::ArrayType:
         case SyntaxKey::NullableType:
            if (!EAttrs::test(mode.attrs, EAttr::NoTypeAllowed)) {
               TypeAttributes attributes = {};
               typeInfo = resolveTypeAttribute(scope, current, attributes,
                  mode.test(EAttr::ReadOnly) ? TAttr::ConstMode : TAttr::None);

               if (attributes.mssgNameLiteral) {
                  mode |= ExpressionAttribute::MssgNameLiteral;
               }
               else if (attributes.newOp) {
                  mode |= ExpressionAttribute::NewOp;
               }
               else if (attributes.typecastOne) {
                  mode |= ExpressionAttribute::CastOp;
               }
               else {
                  if (!attributes.variableOne) {
                     if (attributes.isNonempty())
                        scope.raiseError(errInvalidHint, current);
                  }
                  mode |= ExpressionAttribute::NewVariable;
               }
            }
            else scope.raiseError(errInvalidHint, current);
            break;
         case SyntaxKey::Dimension:
            typeInfo.elementRef = typeInfo.typeRef;
            typeInfo.typeRef = V_OBJARRAY;
            break;
         default:
            break;
      }

      current = current.nextNode();
   }
}

void Compiler::addExtensionMessage(Scope& scope, mssg_t message, ref_t extRef, mssg_t strongMessage, bool internalOne)
{
   NamespaceScope* ns = Scope::getScope<NamespaceScope>(scope, Scope::ScopeLevel::Namespace);

   if (ns->outerExtensionList != nullptr) {
      // COMPILER MAGIC : if it is template extension compilation
      ns->outerExtensionList->add(message, { extRef, strongMessage });
   }
   else {
      IdentifierString sectionName(internalOne ? PRIVATE_PREFIX_NS : "'");
      if (!ns->nsName.empty()) {
         sectionName.append(*ns->nsName);
         sectionName.append('\'');
      }
      sectionName.append(EXTENSION_SECTION);

      MemoryBase* section = scope.module->mapSection(
         scope.module->mapReference(*sectionName, false) | mskMetaExtensionRef, false);

      _logic->writeExtMessageEntry(section, extRef, message, strongMessage);

      ns->declaredExtensions.add(message, { extRef, strongMessage });
   }

   ns->addExtension(message, extRef, strongMessage);
}

void Compiler::addExtensionTemplateMessage(Scope& scope, mssg_t message, ustr_t pattern, bool internalOne)
{
   NamespaceScope* ns = Scope::getScope<NamespaceScope>(scope, Scope::ScopeLevel::Namespace);

   IdentifierString sectionName(internalOne ? PRIVATE_PREFIX_NS : "'");
   if (!ns->nsName.empty()) {
      sectionName.append(*ns->nsName);
      sectionName.append('\'');
   }
   sectionName.append(EXTENSION_SECTION);

   MemoryBase* section = scope.module->mapSection(
      scope.module->mapReference(*sectionName, false) | mskMetaExtensionRef, false);

   _logic->writeExtMessageEntry(section, message, pattern);

   ns->extensionTemplates.add(message, pattern.clone());
}

void Compiler::declareExtension(ClassScope& scope, mssg_t message, bool internalOne)
{
   mssg_t extensionMessage = 0;

   // get generic message
   ref_t signRef = 0;
   ustr_t actionName = scope.module->resolveAction(getAction(message), signRef);
   if (signRef) {
      extensionMessage = overwriteAction(message, scope.module->mapAction(actionName, 0, false));
   }
   else extensionMessage = message;

   // exclude function flag
   extensionMessage = extensionMessage & ~FUNCTION_MESSAGE;

   addExtensionMessage(scope, extensionMessage, scope.reference, message, internalOne);
}

void Compiler::validateType(Scope& scope, ref_t typeRef, SyntaxNode node, bool ignoreUndeclared)
{
   if (!typeRef) {
      switch (node.key) {
         case SyntaxKey::string:
            scope.raiseError(errInvalidSyntax, node);
            break;
         default:
            scope.raiseError(errUnknownClass, node);
            break;
      }
   }

   if (!_logic->isValidType(*scope.moduleScope, typeRef, ignoreUndeclared))
      scope.raiseError(errInvalidType, node);
}

ref_t Compiler :: resolveTypeIdentifier(Scope& scope, ustr_t identifier, SyntaxKey type,
   TAttr mode)
{
   bool declarationMode = (mode & TAttr::DeclarationMode) == TAttr::DeclarationMode;
   bool allowRole = (mode & TAttr::AllowRole) == TAttr::AllowRole;
   bool allowSingleton = (mode & TAttr::AllowSingleton) == TAttr::AllowSingleton;

   ObjectInfo identInfo = scope.mapType(type, identifier, mode);

   switch (identInfo.kind) {
      case ObjectKind::Class:
      case ObjectKind::ClassSelf:
         return identInfo.reference;
      case ObjectKind::Symbol:
         if (declarationMode) {
            return identInfo.reference;
         }
         return 0;            
      case ObjectKind::Singleton:
         if (allowSingleton) {
            return identInfo.reference;
         }
         return 0;
      case ObjectKind::Extension:
         if (allowRole)
            return identInfo.reference;
      default:
         return 0;
   }
}

ref_t Compiler :: mapTemplateType(Scope& scope, SyntaxNode terminal, pos_t paramCounter)
{
   IdentifierString templateName;
   templateName.append(terminal.identifier());
   templateName.append('#');
   templateName.appendInt(paramCounter);

   // NOTE : check it in declararion mode - we need only reference
   return resolveTypeIdentifier(scope, *templateName, terminal.key, TAttr::DeclarationMode);
}

void Compiler::declareTemplateAttributes(Scope& scope, SyntaxNode node,
   TemplateTypeList& parameters, TypeAttributes& attributes, bool declarationMode, bool objectMode)
{
   SyntaxNode current = objectMode ? node.nextNode() : node.firstChild();
   while (current != SyntaxKey::None) {
      switch (current.key) {
         case SyntaxKey::Attribute:
            if (!_logic->validateTypeScopeAttribute(current.arg.reference, attributes))
               scope.raiseWarning(WARNING_LEVEL_1, wrnInvalidHint, current);
            break;
         case SyntaxKey::TemplateArg:
         case SyntaxKey::Type:
         case SyntaxKey::TemplateType:
         {
            TAttr mode = declarationMode ? TAttr::DeclarationMode : TAttr::None;
            if (attributes.mssgNameLiteral)
               mode = mode | TAttr::AllowRole;

            auto typeInfo = resolveStrongTypeAttribute(scope, current, mode);
            parameters.add(typeInfo);

            break;
         }
         default:
            break;
      }

      current = current.nextNode();
   }
}

void Compiler::declareIncludeAttributes(Scope& scope, SyntaxNode node, bool& textBlock)
{
   SyntaxNode current = node.firstChild();
   while (current != SyntaxKey::None) {
      switch (current.key) {
         case SyntaxKey::Attribute:
            if (!_logic->validateIncludeAttribute(current.arg.reference, textBlock))
               scope.raiseWarning(WARNING_LEVEL_1, wrnInvalidHint, current);
            break;
         default:
            break;
      }

      current = current.nextNode();
   }
}

ref_t Compiler :: defineArrayType(Scope& scope, ref_t elementRef, bool declarationMode)
{
   ref_t retVal = _logic->definePrimitiveArray(*scope.moduleScope, elementRef,
      _logic->isEmbeddable(*scope.moduleScope, elementRef));

   if (!retVal && declarationMode)
      retVal = V_OBJARRAY;

   return retVal;
}

ObjectInfo Compiler::defineArrayType(Scope& scope, ObjectInfo info, bool declarationMode, bool readOnly)
{
   ref_t elementRef = info.typeInfo.typeRef;
   ref_t arrayRef = defineArrayType(scope, elementRef, declarationMode);

   info.typeInfo.typeRef = arrayRef;
   info.typeInfo.elementRef = elementRef;
   info.typeInfo.constant = readOnly;

   if (info.mode == TargetMode::Creating)
      info.mode = TargetMode::CreatingArray;

   return info;
}

TypeInfo Compiler :: resolveTypeTemplate(Scope& scope, SyntaxNode node,
   TypeAttributes& attributes, bool declarationMode, bool objectMode)
{
   TemplateTypeList typeList;
   declareTemplateAttributes(scope, node, typeList, attributes, declarationMode, objectMode);

   SyntaxNode terminalNode = node != SyntaxKey::TemplateType ? node : node.firstChild(SyntaxKey::TerminalMask);
   if (attributes.mssgNameLiteral) {
      if (typeList.count() != 1)
         scope.raiseError(errInvalidOperation, node);

      return typeList.get(0);
   }
   else {
      // HOTFIX : generate a temporal template to pass the type
      SyntaxTree dummyTree;
      List<SyntaxNode> parameters({});
      declareTemplateParameters(scope.module, typeList, dummyTree, parameters);

      ref_t templateRef = mapTemplateType(scope, terminalNode, parameters.count());
      if (!templateRef)
         scope.raiseError(errUnknownClass, terminalNode);

      return _templateProcessor->generateClassTemplate(*scope.moduleScope,
         templateRef, parameters, declarationMode, nullptr);
   }
}

ref_t Compiler :: resolveTemplate(ModuleScopeBase& moduleScope, ref_t templateRef,
   ref_t elementRef, bool nullableElement, bool declarationMode)
{
   if (isPrimitiveRef(elementRef))
      elementRef = resolvePrimitiveType(moduleScope, { elementRef });

   TemplateTypeList typeList;
   typeList.add({ elementRef, 0, nullableElement });

   // HOTFIX : generate a temporal template to pass the type
   SyntaxTree dummyTree;
   List<SyntaxNode> parameters({});
   declareTemplateParameters(moduleScope.module, typeList, dummyTree, parameters);

   return _templateProcessor->generateClassTemplate(moduleScope,
      templateRef, parameters, declarationMode, nullptr);
}

ref_t Compiler::resolveStateMachine(Scope& scope, ref_t templateRef, ref_t elementRef)
{
   IdentifierString smName(scope.module->resolveReference(templateRef));

   List<SyntaxNode> parameters({});
   // HOTFIX : generate a temporal template to pass the type
   SyntaxTree dummyTree;
   SyntaxTreeWriter dummyWriter(dummyTree);
   dummyWriter.newNode(SyntaxKey::Root);

   dummyWriter.newNode(SyntaxKey::TemplateArg, elementRef);
   dummyWriter.newNode(SyntaxKey::Type);

   ustr_t referenceName = scope.moduleScope->module->resolveReference(elementRef);
   if (isWeakReference(referenceName)) {
      dummyWriter.appendNode(SyntaxKey::reference, referenceName);
   }
   else dummyWriter.appendNode(SyntaxKey::globalreference, referenceName);

   dummyWriter.closeNode();
   dummyWriter.closeNode();

   dummyWriter.closeNode();

   SyntaxNode current = dummyTree.readRoot().firstChild();
   while (current == SyntaxKey::TemplateArg) {
      parameters.add(current);

      current = current.nextNode();
   }

   smName.append("#1");

   ref_t templateReference = 0;
   if (isWeakReference(*smName)) {
      templateReference = scope.module->mapReference(*smName, true);
   }
   else templateReference = scope.moduleScope->mapFullReference(*smName, true);

   return _templateProcessor->generateClassTemplate(*scope.moduleScope,
      templateReference, parameters, false, nullptr);
}

ref_t Compiler :: resolveWrapperTemplate(ModuleScopeBase& moduleScope, ref_t elementRef, bool nullableElement, bool declarationMode)
{
   if (!elementRef)
      elementRef = moduleScope.buildins.superReference;

   return resolveTemplate(moduleScope, moduleScope.buildins.wrapperTemplateReference, elementRef, nullableElement, declarationMode);
}

ref_t Compiler :: resolveOutWrapperTemplate(ModuleScopeBase& moduleScope, ref_t elementRef, bool nullableElement, bool declarationMode)
{
   if (!elementRef)
      elementRef = moduleScope.buildins.superReference;

   return resolveTemplate(moduleScope, moduleScope.buildins.outWrapperTemplateReference, elementRef, nullableElement, declarationMode);
}

ref_t Compiler::resolveArrayTemplate(ModuleScopeBase& moduleScope, ref_t elementRef, bool nullableElement, bool declarationMode, bool constAttr)
{
   return resolveTemplate(moduleScope, 
      constAttr ? moduleScope.buildins.constArrayTemplateReference : moduleScope.buildins.arrayTemplateReference, elementRef, nullableElement, declarationMode);
}
//
//ref_t Compiler :: resolveNullableTemplate(ModuleScopeBase& moduleScope, ustr_t ns, ref_t elementRef, bool declarationMode)
//{
//   return resolveTemplate(moduleScope, ns, moduleScope.buildins.nullableTemplateReference, elementRef, declarationMode);
//}

ref_t Compiler::resolveArgArrayTemplate(ModuleScopeBase& moduleScope, ref_t elementRef, bool declarationMode)
{
   return resolveTemplate(moduleScope, moduleScope.buildins.argArrayTemplateReference, elementRef, false, declarationMode);
}

TypeInfo Compiler :: resolveTypeScope(Scope& scope, SyntaxNode node, TypeAttributes& attributes,
   TAttr mode)
{
   bool declarationMode = (mode & TAttr::DeclarationMode) == TAttr::DeclarationMode;
   bool constAttr = (mode & TAttr::ConstMode) == TAttr::ConstMode || attributes.constOne;
   bool nullable = false;
   ref_t elementRef = 0;

   SyntaxNode current = node.firstChild();
   while (current != SyntaxKey::None) {
      switch (current.key) {
         case SyntaxKey::Attribute:
            if (!_logic->validateTypeScopeAttribute(current.arg.reference, attributes))
               scope.raiseWarning(WARNING_LEVEL_1, wrnInvalidHint, current);
            break;
         case SyntaxKey::Type:
         {
            auto info = resolveStrongTypeAttribute(scope, current, mode);
            elementRef = info.typeRef;
            nullable = info.nillable;
            if (info.constant) {
               mode = mode | TAttr::ConstMode;
               constAttr |= info.constant;
            }            
            break;
         }
         case SyntaxKey::TemplateType:
            elementRef = resolveTypeAttribute(scope, current, attributes, mode).typeRef;
            break;
         case SyntaxKey::NullableType:
            elementRef = resolveTypeAttribute(scope, current, attributes, mode).typeRef;
            nullable = true;
            break;
         case SyntaxKey::identifier:
         case SyntaxKey::reference:
         case SyntaxKey::globalreference:
            elementRef = resolveTypeIdentifier(scope, current.identifier(), current.key, mode);
            break;
         case SyntaxKey::ArrayType:
            elementRef = resolvePrimitiveType(*scope.moduleScope,
               resolveTypeAttribute(scope, current, attributes, mode), declarationMode);
            break;
         default:
            assert(false);
            break;
      }

      current = current.nextNode();
   }

   if (node == SyntaxKey::ArrayType) {
      if (attributes.variadicOne) {
         return { V_ARGARRAY, elementRef, false, false, constAttr };
      }
      else return { defineArrayType(scope, elementRef, declarationMode), elementRef, false, nullable, constAttr };
   }
   else if (node == SyntaxKey::NullableType) {
      return { elementRef, 0, true, false, constAttr };
   }
   else return {};
}

TypeInfo Compiler :: resolveTypeAttribute(Scope& scope, SyntaxNode node, TypeAttributes& attributes,
   TAttr mode)
{
   bool declarationMode = (mode & TAttr::DeclarationMode) == TAttr::DeclarationMode;

   TypeInfo typeInfo = {};
   switch (node.key) {
      case SyntaxKey::TemplateArg:
         typeInfo = resolveTypeAttribute(scope, node.firstChild(), attributes, mode);
         break;
      case SyntaxKey::Type:
      case SyntaxKey::ClosureReturnType:
      {
         if (node.arg.reference)
            return { node.arg.reference };

         SyntaxNode current = node.firstChild();
         if (current == SyntaxKey::Type || current == SyntaxKey::ArrayType || current == SyntaxKey::NullableType) {
            // !! should be refactored
            typeInfo = resolveTypeAttribute(scope, current, attributes, mode);
         }
         else if (current == SyntaxKey::TemplateType) {
            typeInfo = resolveTypeTemplate(scope, current, attributes, declarationMode);
         }
         else if (SyntaxTree::test(current.key, SyntaxKey::TerminalMask)) {
            if (current.nextNode() == SyntaxKey::TemplateArg) {
               // !! should be refactored : TemplateType should be used instead
               typeInfo = resolveTypeTemplate(scope, current, attributes, declarationMode);
            }
            else typeInfo = resolveTypeIdentifier(scope, current.identifier(), current.key, mode);
         }
         else assert(false);
         break;
      }
      case SyntaxKey::TemplateType:
         typeInfo = resolveTypeTemplate(scope, node, attributes, declarationMode);
         break;
      case SyntaxKey::ArrayType:
      {
         typeInfo = resolveTypeScope(scope, node, attributes, mode);

         if (attributes.variadicOne)
            scope.raiseError(errInvalidOperation, node);
         break;
      }
      case SyntaxKey::NullableType:
         if (node.arg.reference)
            return { node.arg.reference, 0, true };

         typeInfo = resolveTypeScope(scope, node, attributes, mode);
         break;
      default:
         if (SyntaxTree::test(node.key, SyntaxKey::TerminalMask)) {
            typeInfo.typeRef = resolveTypeIdentifier(scope, node.identifier(), node.key, mode);
         }
         else assert(false);
         break;
   }

   if ((mode & TAttr::ConstMode) == TAttr::ConstMode)
      typeInfo.constant = true;

   validateType(scope, typeInfo.typeRef, node, declarationMode);

   return typeInfo;
}

TypeInfo Compiler :: resolveStrongTypeAttribute(Scope& scope, SyntaxNode node, TAttr mode)
{
   bool allowPrimitive = (mode & TAttr::AllowPrimitives) == TAttr::AllowPrimitives;
   bool declarationMode = (mode & TAttr::DeclarationMode) == TAttr::DeclarationMode;

   TypeAttributes typeAttributes = {};
   TypeInfo typeInfo = resolveTypeAttribute(scope, node, typeAttributes, mode);
   if (typeAttributes.isNonempty())
      scope.raiseError(errInvalidOperation, node);

   if (!allowPrimitive && isPrimitiveRef(typeInfo.typeRef)) {
      return { resolvePrimitiveType(*scope.moduleScope, typeInfo, declarationMode) };
   }
   else return typeInfo;
}

int Compiler::resolveSize(Scope& scope, SyntaxNode node)
{
   Interpreter interpreter(scope.moduleScope, _logic);

   ObjectInfo retVal = evalObject(/*interpreter, */scope, node);

   if (retVal.kind == ObjectKind::IntLiteral) {
      return retVal.extra;
   }
   else {
      scope.raiseError(errInvalidSyntax, node);

      return 0;
   }
}

void Compiler::readFieldAttributes(ClassScope& scope, SyntaxNode node, FieldAttributes& attrs, bool declarationMode)
{
   SyntaxNode current = node.firstChild();
   while (current != SyntaxKey::None) {
      switch (current.key) {
         case SyntaxKey::Autogenerated:
            attrs.ignoreDuplicates = attrs.autogenerated = true;
            break;
         case SyntaxKey::Attribute:
            if (!_logic->validateFieldAttribute(current.arg.reference, attrs))
               scope.raiseError(errInvalidHint, current);
            break;
         case SyntaxKey::Type:
         case SyntaxKey::TemplateType:
         case SyntaxKey::NullableType:
            if (!attrs.typeInfo.typeRef) {
               TypeAttributes typeAttributes = {};
               TAttr mode = attrs.isConstant ? TAttr::ConstMode : TAttr::None;
               if (declarationMode && !test(scope.info.header.flags, elStructureRole))
                  mode = mode | TAttr::DeclarationMode;

               // HOTFIX : we have to resolve a field type immediately for the structures even in declaration mode
               attrs.typeInfo = resolveTypeAttribute(scope, current, typeAttributes, mode);
               if (typeAttributes.isNonempty())
                  scope.raiseError(errInvalidHint, current);
            }
            else scope.raiseError(errInvalidHint, current);
            break;
         case SyntaxKey::Dimension:
            if (!attrs.size && attrs.typeInfo.typeRef && !attrs.inlineArray) {
               if (current.arg.value) {
                  attrs.size = current.arg.value;
               }
               else attrs.size = resolveSize(scope, current.firstChild(SyntaxKey::TerminalMask));
               attrs.fieldArray = true;
            }
            else scope.raiseError(errInvalidHint, current);
            break;
         case SyntaxKey::ArrayType:
            if (!attrs.size) {
               attrs.size = -1;

               readFieldAttributes(scope, current, attrs, declarationMode);

               if (attrs.typeInfo.isPrimitive())
                  attrs.typeInfo = { resolvePrimitiveType(*scope.moduleScope, attrs.typeInfo, declarationMode) };

               if (!declarationMode) {
                  resolveArrayTemplate(*scope.moduleScope,
                     attrs.typeInfo.typeRef, attrs.typeInfo.nillable, declarationMode, false);
               }
            }
            else if (attrs.size == -1) {
               // if it is a nested array
               readFieldAttributes(scope, current, attrs, declarationMode);
               attrs.typeInfo = { resolveArrayTemplate(*scope.moduleScope,
                  attrs.typeInfo.typeRef, attrs.typeInfo.nillable, declarationMode, false)};
            }
            else scope.raiseError(errInvalidHint, current);
            break;
         default:
            break;
      }

      current = current.nextNode();
   }
}

void Compiler :: declareFieldAttributes(ClassScope& scope, SyntaxNode node, FieldAttributes& attrs)
{
   readFieldAttributes(scope, node, attrs, true);

   //HOTFIX : recognize raw data
   if (attrs.typeInfo.isPrimitive()) {
      bool valid = true;
      switch (attrs.typeInfo.typeRef) {
         case V_AUTO:
            valid = !test(scope.info.header.flags, elStructure);
            break;
         case V_INTBINARY:
            switch (attrs.size) {
               case 1:
                  attrs.typeInfo.typeRef = V_INT8;
                  attrs.fieldArray = false;
                  break;
               case 2:
                  attrs.typeInfo.typeRef = V_INT16;
                  attrs.fieldArray = false;
                  break;
               case 4:
                  attrs.typeInfo.typeRef = V_INT32;
                  attrs.fieldArray = false;
                  break;
               case 8:
                  attrs.typeInfo.typeRef = V_INT64;
                  attrs.fieldArray = false;
                  break;
               default:
                  valid = false;
                  break;
            }
            break;
         case V_UINTBINARY:
            switch (attrs.size) {
               case 1:
                  attrs.typeInfo.typeRef = V_UINT8;
                  attrs.fieldArray = false;
                  break;
               case 2:
                  attrs.typeInfo.typeRef = V_UINT16;
                  attrs.fieldArray = false;
                  break;
               case 4:
                  attrs.typeInfo.typeRef = V_UINT32;
                  attrs.fieldArray = false;
                  break;
               default:
                  valid = false;
                  break;
            }
            break;
         case V_WORDBINARY:
            switch (attrs.size) {
               case 4:
                  attrs.typeInfo.typeRef = V_WORD32;
                  attrs.fieldArray = false;
                  break;
               case 8:
                  attrs.typeInfo.typeRef = V_WORD64;
                  attrs.fieldArray = false;
                  break;
               default:
                  valid = false;
                  break;
            }
            break;
         case V_EXTMESSAGE:
            switch (scope.moduleScope->ptrSize) {
               case 4:
                  attrs.typeInfo.typeRef = V_EXTMESSAGE64;
                  attrs.size = 8;
                  attrs.fieldArray = false;
                  break;
               case 8:
                  attrs.typeInfo.typeRef = V_EXTMESSAGE128;
                  attrs.size = 16;
                  attrs.fieldArray = false;
                  break;
               default:
                  valid = false;
                  break;
            }
            break;
         case V_MSSGBINARY:
            switch (attrs.size) {
               case 4:
                  attrs.typeInfo.typeRef = V_MESSAGE;
                  attrs.fieldArray = false;
                  break;
               default:
                  valid = false;
                  break;
            }
            break;
         case V_SUBJBINARY:
            switch (attrs.size) {
               case 4:
                  attrs.typeInfo.typeRef = V_MESSAGENAME;
                  attrs.fieldArray = false;
                  break;
               default:
                  valid = false;
                  break;
            }
            break;
         case V_FLOATBINARY:
            switch (attrs.size) {
               case 8:
                  attrs.typeInfo.typeRef = V_FLOAT64;
                  attrs.fieldArray = false;
                  break;
               case 4:
                  attrs.typeInfo.typeRef = V_FLOAT32;
                  attrs.fieldArray = false;
                  break;
               default:
                  valid = false;
                  break;
            }
            break;
         case V_POINTER:
            switch (attrs.size) {
               case 4:
                  attrs.typeInfo.typeRef = V_PTR32;
                  attrs.fieldArray = false;
                  break;
               case 8:
                  attrs.typeInfo.typeRef = V_PTR64;
                  attrs.fieldArray = false;
                  break;
               case 0:
                  attrs.fieldArray = false;
                  attrs.size = scope.moduleScope->ptrSize;
                  if (attrs.size == 4) {
                     attrs.typeInfo.typeRef = V_PTR32;
                  }
                  else if (attrs.size == 8) {
                     attrs.typeInfo.typeRef = V_PTR64;
                  }
                  else assert(false);
                  break;
               default:
                  valid = false; 
                  break;
            }
            break;
         case V_FUNCTION_PTR:
            attrs.fieldArray = false;
            attrs.size = scope.moduleScope->ptrSize;
            if (attrs.size == 4) {
               attrs.typeInfo.typeRef = V_FUNC_PTR32;
            }
            else if (attrs.size == 8) {
               attrs.typeInfo.typeRef = V_FUNC_PTR64;
            }
            else assert(false);
            break;
         case V_WINAPI_FUNC_PTR:
            attrs.fieldArray = false;
            attrs.size = scope.moduleScope->ptrSize;
            if (attrs.size == 4) {
               attrs.typeInfo.typeRef = V_WINAPI_FUNC_PTR32;
            }
            else if (attrs.size == 8) {
               attrs.typeInfo.typeRef = V_FUNC_PTR64;
            }
            else assert(false);
            break;
         default:
            valid = false;
            break;
      }

      if (!valid)
         scope.raiseError(errInvalidHint, node.findChild(SyntaxKey::Name));
   }
}

static inline int newLocalAddr(int disp, int allocated)
{
   return -disp - allocated;
}

int Compiler::allocateLocalAddress(Scope& scope, int size, bool binaryArray)
{
   int retVal = 0;

   CodeScope* codeScope = Scope::getScope<CodeScope>(scope, Scope::ScopeLevel::Code);
   if (codeScope != nullptr) {
      if (binaryArray)
         codeScope->allocLocalAddress(4);

      retVal = codeScope->allocLocalAddress(size);
   }
   else {
      SymbolScope* symbolScope = Scope::getScope<SymbolScope>(scope, Scope::ScopeLevel::Symbol);
      assert(symbolScope != nullptr);

      if (binaryArray)
         symbolScope->allocLocalAddress(4);

      retVal = symbolScope->allocLocalAddress(size);
   }

   return newLocalAddr(sizeof(intptr_t), retVal);
}

int Compiler::resolveArraySize(Scope& scope, SyntaxNode node)
{
   Interpreter interpreter(scope.moduleScope, _logic);
   ObjectInfo retVal = evalExpression(interpreter, scope, node, {});
   switch (retVal.kind) {
      case ObjectKind::IntLiteral:
         return retVal.extra;
         break;
      default:
         scope.raiseError(errInvalidOperation, node);
         return 0;
   }
}

void Compiler :: markYieldVariable(Scope& scope, ref_t localOffset)
{
   StatemachineClassScope* smScope = Scope::getScope<StatemachineClassScope>(scope, Scope::ScopeLevel::Statemachine);

   IdentifierString tmpName("#");
   tmpName.appendHex(localOffset);

   FieldAttributes attrs = { };
   bool valid = generateClassField(*smScope, attrs, *tmpName, 0, {}, false);
   assert(valid);

   auto fieldInfo = smScope->mapField(*tmpName, ExpressionAttribute::None);

   smScope->localMappings.add(localOffset, fieldInfo.reference);
}

DeclarationError Compiler :: declareVariable(Scope& scope, ustr_t identifier, TypeInfo typeInfo, ObjectInfo& variable, int& size,
   ExprScope* exprScope, CodeScope* codeScope, MethodScope* methodScope)
{
   variable.typeInfo = typeInfo;
   variable.kind = ObjectKind::Local;

   if (size != 0 && variable.typeInfo.typeRef != 0) {
      if (!variable.typeInfo.isPrimitive()) {
         // if it is a primitive array
         variable.typeInfo.elementRef = variable.typeInfo.typeRef;
         variable.typeInfo.typeRef = _logic->definePrimitiveArray(*scope.moduleScope, variable.typeInfo.elementRef, true);
      }
      else return DeclarationError::Hint;
   }
   else if (_logic->isPrimitiveArrRef(variable.typeInfo.typeRef)) {
      // if it is an array reference
      variable.typeInfo.typeRef = resolvePrimitiveType(*scope.moduleScope, variable.typeInfo, false);
      variable.typeInfo.elementRef = 0;
   }

   ClassInfo localInfo;
   //bool binaryArray = false;
   if (!_logic->defineClassInfo(*scope.moduleScope, localInfo, variable.typeInfo.typeRef))
      return DeclarationError::Type;

   if (variable.typeInfo.typeRef == V_BINARYARRAY)
      // HOTFIX : recognize binary array actual size
      localInfo.size *= _logic->defineStructSize(*scope.moduleScope, variable.typeInfo.elementRef).size;

   if (_logic->isEmbeddableArray(localInfo.header.flags) && size != 0) {
      //binaryArray = true;
      size = size * (-((int)localInfo.size));

      variable.reference = allocateLocalAddress(*codeScope, size, true);
   }
   else if (_logic->isEmbeddableStruct(localInfo.header.flags) && size == 0 && !variable.typeInfo.nillable) {
      size = align(_logic->defineStructSize(localInfo).size,
         scope.moduleScope->rawStackAlignment);

      variable.reference = allocateLocalAddress(*codeScope, size, false);
   }
   else if (size != 0) {
      return DeclarationError::Operation;
   }
   else {
      variable.reference = codeScope->newLocal();
      if (methodScope && methodScope->isYieldable()) {
         // NOTE : yieildable method is a special case when the referece variable is declared as a special class field
         markYieldVariable(scope, variable.reference);
      }
   }

   if (exprScope)
      exprScope->syncStack();

   if (!codeScope->locals.exist(identifier)) {
      codeScope->mapNewLocal(identifier, variable.reference, variable.typeInfo,
         size, true);
   }
   else return DeclarationError::Duplicate;

   if (_checkHiddenDeclaration) {
      ObjectInfo hiddenInfo = scope.mapIdentifier(identifier, false, EAttr::Superior);
      switch (hiddenInfo.kind) {
         case ObjectKind::Local:
         case ObjectKind::LocalAddress:
            return DeclarationError::HiddenLocal;
         case ObjectKind::Field:
         case ObjectKind::FieldAddress:
            return DeclarationError::HiddenField;
         default:
            break;
      }
   }

   return DeclarationError::None;
}

bool Compiler :: declareVariable(Scope& scope, SyntaxNode terminal, TypeInfo typeInfo, bool ignoreDuplicate)
{
   int size = 0;
   if (terminal == SyntaxKey::IndexerOperation) {
      // COMPILER MAGIC : if it is a fixed-sized array
      size = resolveArraySize(scope, terminal.firstChild(SyntaxKey::ScopeMask));

      terminal = terminal.findChild(SyntaxKey::Object).findChild(SyntaxKey::identifier);
   }

   ExprScope* exprScope = Scope::getScope<ExprScope>(scope, Scope::ScopeLevel::Expr);
   CodeScope* codeScope = Scope::getScope<CodeScope>(scope, Scope::ScopeLevel::Code);
   MethodScope* methodScope = Scope::getScope<MethodScope>(scope, Scope::ScopeLevel::Method);
   if (codeScope == nullptr) {
      scope.raiseError(errInvalidOperation, terminal);
      return false; // the code will never be reached
   }

   IdentifierString identifier(terminal.identifier());
   if (ignoreDuplicate) {
      auto var = codeScope->mapIdentifier(*identifier, false, EAttr::None);
      switch (var.kind) {
         case ObjectKind::Local:
         case ObjectKind::LocalAddress:
            // exit if the variable with this names does exist
            return false;
         default:
            break;
      }
   }

   ObjectInfo variable = {};
   DeclarationError err = declareVariable(scope, *identifier, typeInfo, variable, size, exprScope, codeScope, methodScope);
   switch (err) {
      case DeclarationError::Hint:
         scope.raiseError(errInvalidHint, terminal);
         break;
      case DeclarationError::Duplicate:
         scope.raiseError(errDuplicatedLocal, terminal);
         break;
      case DeclarationError::Type:
         scope.raiseError(errUnknownVariableType, terminal);
         break;
      case DeclarationError::Operation:
         scope.raiseError(errInvalidOperation, terminal);
         break;
      case DeclarationError::HiddenLocal:
         scope.raiseWarning(WARNING_LEVEL_2, wrnHiddenLocal, terminal);
         break;
      case DeclarationError::HiddenField:
         scope.raiseWarning(WARNING_LEVEL_2, wrnHiddenField, terminal);
         break;
      default:
         break;
   }

   if (_trackingUnassigned) {
      if (size > 0) {
         codeScope->localNodes.add(-(int)variable.reference, terminal);
      }
      else codeScope->localNodes.add((int)variable.reference, terminal);
   }

   return true;
}

static inline ref_t mapClassConst(ModuleScopeBase* moduleScope, ref_t reference)
{
   IdentifierString name(moduleScope->module->resolveReference(reference));
   name.append(STATICFIELD_POSTFIX);

   return moduleScope->mapAnonymous(*name + 1);
}

static inline bool isInherited(ModuleBase* module, ref_t reference, ref_t staticRef)
{
   ustr_t name = module->resolveReference(reference);
   ustr_t statName = module->resolveReference(staticRef);
   size_t len = getlength(name);

   if (statName[len] == '#' && statName.compare(name, len)) {
      return true;
   }
   else return false;
}

bool Compiler::evalAccumClassConstant(ustr_t constName, ClassScope& scope, SyntaxNode node, ObjectInfo& constInfo)
{
   auto it = scope.info.statics.getIt(constName);
   assert(!it.eof());

   ref_t collectionTypeRef = resolveStrongType(scope, constInfo.typeInfo);
   ClassInfo collectionInfo;
   if (!_logic->defineClassInfo(*scope.moduleScope, collectionInfo, collectionTypeRef, false, true))
      return false;

   if (!test(collectionInfo.header.flags, elDynamicRole))
      scope.raiseError(errInvalidOperation, node);

   bool byValue = _logic->isEmbeddableArray(*scope.moduleScope, collectionTypeRef);

   Interpreter interpreter(scope.moduleScope, _logic);

   bool newOne = true;
   if (constInfo.reference != INVALID_REF) {
      // HOTFIX : inherit accumulating attribute list
      ClassInfo parentInfo;
      scope.moduleScope->loadClassInfo(parentInfo, scope.info.header.parentRef);
      ref_t targtListRef = (*it).valueRef & ~mskAnyRef;
      ref_t parentListRef = parentInfo.statics.get(constName).valueRef & ~mskAnyRef;

      if (parentListRef != INVALID_REF && !isInherited(scope.module, scope.reference, targtListRef)) {
         constInfo.reference = mapClassConst(scope.moduleScope, scope.reference);

         // inherit the parent list
         interpreter.copyConstCollection(parentListRef, constInfo.reference, byValue);
      }
      else constInfo.reference = (*it).valueRef & ~mskAnyRef;

      newOne = false;
   }
   else constInfo.reference = mapClassConst(scope.moduleScope, scope.reference);

   decltype(auto) fieldInfo = *(collectionInfo.fields.start());
   /*ref_t elementTypeRef = */resolveStrongType(scope, { fieldInfo.typeInfo.elementRef });

   ObjectInfo value = evalExpression(interpreter, scope, node, {});
   if (value.kind == ObjectKind::Symbol && value.reference == scope.reference) {
      // HOTFIX : recognize the class
      value = { ObjectKind::Class, { scope.info.header.classRef }, scope.reference };
   }

   ArgumentsInfo arguments;
   arguments.add(value);

   interpreter.createConstCollection(constInfo.reference, newOne ? collectionTypeRef : 0, arguments, byValue);

   (*it).valueRef = constInfo.reference | (byValue ? mskConstant : mskConstArray);
   if (!(*it).offset) {
      scope.info.header.staticSize++;

      (*it).offset = -((int)scope.info.header.staticSize);
   }

   return true;
}

bool Compiler::evalClassConstant(ustr_t constName, ClassScope& scope, SyntaxNode node, ObjectInfo& constInfo)
{
   Interpreter interpreter(scope.moduleScope, _logic);
   MetaScope metaScope(&scope, Scope::ScopeLevel::Class);

   auto it = scope.info.statics.getIt(constName);
   assert(!it.eof());

   ObjectInfo retVal = evalExpression(interpreter, metaScope, node, {}, false, false);
   bool setIndex = false;
   switch (retVal.kind) {
   case ObjectKind::SelfName:
      constInfo.typeInfo = { V_STRING };
      constInfo.reference = mskNameLiteralRef;
      setIndex = true;
      break;
   case ObjectKind::SelfPackage:
      constInfo.typeInfo = { };
      constInfo.reference = mskPackageRef;
      setIndex = true;
      break;
   case ObjectKind::StringLiteral:
   case ObjectKind::WideStringLiteral:
   case ObjectKind::IntLiteral:
   case ObjectKind::Float64Literal:
   case ObjectKind::Float32Literal:
      constInfo.typeInfo = retVal.typeInfo;
      constInfo.reference = generateConstant(scope, retVal, 0);
      break;
   default:
      return false;
   }

   (*it).valueRef = constInfo.reference;
   if (setIndex && !(*it).offset) {
      scope.info.header.staticSize++;

      (*it).offset = -((int)scope.info.header.staticSize);
   }

   return true;
}

void Compiler::recreateFieldType(ClassScope& scope, SyntaxNode node, ustr_t fieldName)
{
   SyntaxNode current = node.firstChild();
   while (current != SyntaxKey::None) {
      if (current.key == SyntaxKey::Field) {
         ustr_t name = current.findChild(SyntaxKey::Name).firstChild(SyntaxKey::TerminalMask).identifier();

         if (name.compare(fieldName)) {
            FieldAttributes attrs = {};
            readFieldAttributes(scope, current, attrs, false);

            break;
         }
      }

      current = current.nextNode();
   }
}

bool Compiler::evalInitializers(ClassScope& scope, SyntaxNode node)
{
   bool found = false;
   bool evalulated = true;

   SyntaxNode current = node.firstChild();
   while (current != SyntaxKey::None) {
      if (current == SyntaxKey::AssignOperation) {
         found = true;

         SyntaxNode lnode = current.findChild(SyntaxKey::Object);
         ObjectInfo target = mapObject(scope, lnode, EAttr::None);
         switch (target.kind) {
         case ObjectKind::Field:
            evalulated = false;
            break;
         case ObjectKind::ClassConstant:
            if (target.reference == INVALID_REF) {
               ustr_t fieldName = lnode.firstChild(SyntaxKey::TerminalMask).identifier();

               if (evalClassConstant(fieldName,
                  scope, current.firstChild(SyntaxKey::ScopeMask), target))
               {
                  current.setKey(SyntaxKey::Idle);
               }
               else scope.raiseError(errInvalidOperation, current);
            }
            break;
         case ObjectKind::StaticField:
            if (!current.arg.reference) {
               current.setArgumentReference(compileStaticAssigning(scope, current));
            }
            break;
         default:
            evalulated = false;
            break;
         }
      }
      else if (current == SyntaxKey::AddAssignOperation) {
         SyntaxNode lnode = current.findChild(SyntaxKey::Object);
         ObjectInfo target = mapObject(scope, lnode, EAttr::None);
         switch (target.kind) {
         case ObjectKind::ClassConstant:
         case ObjectKind::StaticConstField:
            if (evalAccumClassConstant(lnode.firstChild(SyntaxKey::TerminalMask).identifier(),
               scope, current.firstChild(SyntaxKey::ScopeMask), target))
            {
               current.setKey(SyntaxKey::Idle);
            }
            else {
               // HOTFIX : try to create the field property
               recreateFieldType(scope, node, lnode.firstChild(SyntaxKey::TerminalMask).identifier());
               if (evalAccumClassConstant(lnode.firstChild(SyntaxKey::TerminalMask).identifier(),
                  scope, current.firstChild(SyntaxKey::ScopeMask), target))
               {
                  current.setKey(SyntaxKey::Idle);
               }
               else scope.raiseError(errInvalidOperation, current);
            }
            break;
         default:
            evalulated = false;
            break;
         }
      }
      current = current.nextNode();
   }

   return !found || evalulated;
}

ObjectInfo Compiler::mapClassSymbol(Scope& scope, ref_t classRef)
{
   if (classRef) {
      ObjectInfo retVal = { ObjectKind::Class };
      retVal.reference = classRef;

      ref_t classClassRef = scope.moduleScope->cachedClassReferences.get(classRef);
      if (!classClassRef) {
         ClassInfo info;
         scope.moduleScope->loadClassInfo(info, classRef, true);

         classClassRef = test(info.header.flags, elClassClass) ? classRef : info.header.classRef;

         scope.moduleScope->cachedClassReferences.add(classRef, classClassRef);
      }

      retVal.typeInfo = { classClassRef };

      MethodScope* methodScope = Scope::getScope<MethodScope>(scope, Scope::ScopeLevel::Method);
      ClassScope* classScope = Scope::getScope<ClassScope>(scope, Scope::ScopeLevel::Class);
      if (classScope != nullptr && (classScope->reference == retVal.typeInfo.typeRef))
      {
         retVal.kind = ObjectKind::ClassSelf;
      }
      else if (methodScope != nullptr && methodScope->constructorMode && classClassRef == retVal.typeInfo.typeRef) {
         retVal.kind = ObjectKind::ClassSelf;
      }

      return retVal;
   }
   else return {};
}

ExternalInfo Compiler :: mapExternal(Scope& scope, SyntaxNode node, ObjectInfo& source)
{
   if (source.kind == ObjectKind::ExternLibrary) {
      ref_t nameRef = source.reference;

      ustr_t dllAlias = node.firstChild(SyntaxKey::TerminalMask).identifier();
      ustr_t functionName = SyntaxTree::gotoNode(node, SyntaxKey::Message).firstChild(SyntaxKey::TerminalMask).identifier();

      if (functionName.empty()) {
         functionName = dllAlias;
         dllAlias = RT_FORWARD;
      }
      else if (nameRef)
         dllAlias = scope.module->resolveConstant(nameRef);

      return scope.moduleScope->mapExternal(dllAlias, functionName);
   }
   else if (source.typeInfo.typeRef == V_WINAPI_FUNC_PTR32) {
      return { ExternalType::WinApi, 0 };
   }
   else if (source.typeInfo.typeRef == V_WINAPI_FUNC_PTR32) {
      return { ExternalType::Standard, 0 };
   }

   assert(false);
   return {};
}

ExternalInfo Compiler :: mapExternalVariable(Scope& scope, SyntaxNode node, ref_t nameRef)
{
   IdentifierString variableName("##", node.findChild(SyntaxKey::Name).firstChild(SyntaxKey::TerminalMask).identifier());
   ustr_t dllAlias = node.firstChild(SyntaxKey::GetExpression).firstChild(SyntaxKey::Expression).findChild(SyntaxKey::Object).firstChild(SyntaxKey::TerminalMask).identifier();

   if (dllAlias.empty() || variableName.length() <= 2)
      scope.raiseError(errInvalidOperation, node);

   if (nameRef)
      dllAlias = scope.module->resolveConstant(nameRef);

   return scope.moduleScope->mapExternal(dllAlias, *variableName);
}

SyntaxNode Compiler::addStaticInitializerMethod(ClassScope& scope, SyntaxNode node)
{
   SyntaxNode rootNode = node.parentNode();
   while (rootNode != SyntaxKey::Class) {
      rootNode = rootNode.parentNode();
   }

   SyntaxNode staticInitializer = rootNode.firstChild(SyntaxKey::StaticInitializerMethod);
   if (staticInitializer == SyntaxKey::None) {
      ReferenceProperName sectionName(scope.module->resolveReference(scope.reference));
      sectionName.append(INITIALIZER_SECTION);

      ref_t actionRef = scope.moduleScope->mapAnonymous(*sectionName);

      staticInitializer = rootNode.appendChild(SyntaxKey::StaticInitializerMethod, actionRef);

      scope.addAttribute(ClassAttribute::Initializer, actionRef);
   }

   return staticInitializer;
}

ref_t Compiler::compileStaticAssigning(ClassScope& scope, SyntaxNode node)
{
   SyntaxNode staticInitializer = addStaticInitializerMethod(scope, node);

   SyntaxTreeWriter writer(staticInitializer);
   SyntaxTree::copyNode(writer, node, true);

   return staticInitializer.arg.reference;
}

mssg_t Compiler::resolveOperatorMessage(ModuleScopeBase* scope, int operatorId)
{
   switch (operatorId) {
      case INDEX_OPERATOR_ID:
         return scope->buildins.refer_message;
      case ADD_OPERATOR_ID:
         return scope->buildins.add_message;
      case SUB_OPERATOR_ID:
         return scope->buildins.sub_message;
      case MUL_OPERATOR_ID:
         return scope->buildins.mul_message;
      case DIV_OPERATOR_ID:
         return scope->buildins.div_message;
      case BAND_OPERATOR_ID:
         return scope->buildins.band_message;
      case BOR_OPERATOR_ID:
         return scope->buildins.bor_message;
      case BXOR_OPERATOR_ID:
         return scope->buildins.bxor_message;
      case IF_OPERATOR_ID:
         return scope->buildins.if_message;
      case IF_ELSE_OPERATOR_ID:
         return overwriteArgCount(scope->buildins.if_message, 3);
      case EQUAL_OPERATOR_ID:
         return scope->buildins.equal_message;
      case NOTEQUAL_OPERATOR_ID:
         return scope->buildins.notequal_message;
      case LESS_OPERATOR_ID:
         return scope->buildins.less_message;
      case GREATER_OPERATOR_ID:
         return scope->buildins.greater_message;
      case NOT_OPERATOR_ID:
         return scope->buildins.not_message;
      case NOTLESS_OPERATOR_ID:
         return scope->buildins.notless_message;
      case NOTGREATER_OPERATOR_ID:
         return scope->buildins.notgreater_message;
      case NEGATE_OPERATOR_ID:
         return scope->buildins.negate_message;
      case VALUE_OPERATOR_ID:
         return scope->buildins.value_message;
      case SET_INDEXER_OPERATOR_ID:
         return scope->buildins.set_refer_message;
      case AND_OPERATOR_ID:
         return scope->buildins.and_message;
      case OR_OPERATOR_ID:
         return scope->buildins.or_message;
      case XOR_OPERATOR_ID:
         return scope->buildins.xor_message;
      case SHL_OPERATOR_ID:
         return scope->buildins.shl_message;
      case SHR_OPERATOR_ID:
         return scope->buildins.shr_message;
      case BNOT_OPERATOR_ID:
         return scope->buildins.bnot_message;
      default:
         return 0;
   }
}

static inline bool DoesOperationSupportConvertableIntLiteral(int operatorId)
{
   switch (operatorId) {
      case ADD_OPERATOR_ID:
      case SUB_OPERATOR_ID:
      case LESS_OPERATOR_ID:
      case EQUAL_OPERATOR_ID:
      case NOTEQUAL_OPERATOR_ID:
      case ELSE_OPERATOR_ID:
      case MUL_OPERATOR_ID:
      case DIV_OPERATOR_ID:
      case NOTLESS_OPERATOR_ID:
      case GREATER_OPERATOR_ID:
      case NOTGREATER_OPERATOR_ID:
      case BAND_OPERATOR_ID:
      case BOR_OPERATOR_ID:
      case BXOR_OPERATOR_ID:
      case BNOT_OPERATOR_ID:
      case AND_OPERATOR_ID:
      case OR_OPERATOR_ID:
      case XOR_OPERATOR_ID:
      case ADD_ASSIGN_OPERATOR_ID:
      case SUB_ASSIGN_OPERATOR_ID:
      case MUL_ASSIGN_OPERATOR_ID:
      case DIV_ASSIGN_OPERATOR_ID:
      case SET_INDEXER_OPERATOR_ID:
         return true;
      default:
         return false;
   }
}

static inline bool isLOperandMutable(int operatorId)
{
   switch (operatorId) {
      case ADD_ASSIGN_OPERATOR_ID:
      case SUB_ASSIGN_OPERATOR_ID:
      case MUL_ASSIGN_OPERATOR_ID:
      case DIV_ASSIGN_OPERATOR_ID:
      case SET_INDEXER_OPERATOR_ID:
         return true;
      default:
         return false;
   }
}

static inline void parseMessageAndGoToArguments(SyntaxNode& current, IdentifierString& messageStr)
{
   if (current == SyntaxKey::Message) {
      SyntaxNode terminal = current.firstChild(SyntaxKey::TerminalMask);

      messageStr.copy(terminal.identifier());

      current = current.nextNode();
   }

   // HOTFIX : fix the current problem with resolving template extension
   while (current == SyntaxKey::Type) {
      current.injectNode(SyntaxKey::Type);
      current.setKey(SyntaxKey::TemplateArg);

      current = current.nextNode();
   }

   // HOTFIX : skip tempalte args
   while (current == SyntaxKey::TemplateArg)
      current = current.nextNode();
}

mssg_t Compiler::mapMessage(Scope& scope, SyntaxNode current, bool propertyMode,
   bool extensionMode, bool probeMode)
{
   if (current.key == SyntaxKey::Message && current.arg.reference)
      return current.arg.reference;

   ref_t flags = propertyMode ? PROPERTY_MESSAGE : 0;
   if (extensionMode)
      flags |= FUNCTION_MESSAGE;

   IdentifierString messageStr;
   parseMessageAndGoToArguments(current, messageStr);

   pos_t argCount = 1;
   while (current != SyntaxKey::None) {
      argCount++;

      current = current.nextNode(SyntaxKey::ScopeMask);
   }

   if (argCount >= ARG_COUNT) {
      flags |= VARIADIC_MESSAGE;
      argCount = 2;
   }

   if (messageStr.empty()) {
      flags |= FUNCTION_MESSAGE;

      // if it is an implicit message
      messageStr.copy(probeMode ? TRY_INVOKE_MESSAGE : INVOKE_MESSAGE);
   }

   if (test(flags, FUNCTION_MESSAGE))
      // exclude the target from the arg counter for the function
      argCount--;

   ref_t actionRef = scope.module->mapAction(*messageStr, 0, false);

   return encodeMessage(actionRef, argCount, flags);
}

static inline ref_t targetResolver(void* param, mssg_t mssg)
{
   return ((ResolvedMap*)param)->get(mssg);
}

static void mergeExtensionLists(ExtensionMap* target, ExtensionMap* source)
{
   for (auto it = source->start(); !it.eof(); ++it) {
      decltype(auto) pair = *it;

      if (!target->exist(it.key(), pair)) {
         target->add(it.key(), pair);
      }
   }
}

ref_t Compiler :: compileExtensionDispatcher(BuildTreeWriter& writer, NamespaceScope& scope, mssg_t genericMessage,
   ref_t outputRef, bool withDebugInfo)
{
   ref_t extRef = scope.moduleScope->mapAnonymous();
   ClassScope classScope(&scope, extRef, Visibility::Private, withDebugInfo);
   declareClassParent(classScope.info.header.parentRef, classScope, {});
   classScope.extensionDispatcher = true;
   classScope.info.header.classRef = classScope.reference;
   classScope.extensionClassRef = scope.moduleScope->buildins.superReference;
   generateClassFlags(classScope, elExtension | elSealed);

   classScope.info.attributes.exclude({ 0, ClassAttribute::RuntimeLoadable });

   // create a new overload list
   ClassInfo::MethodMap methods({});
   ResolvedMap targets(0);
   for (decltype(auto) it = scope.extensions.getIt(genericMessage); !it.eof(); it = scope.extensions.nextIt(genericMessage, it)) {
      decltype(auto) extInfo = *it;

      methods.add(extInfo.value2, { false, 0, 0, 0, genericMessage | FUNCTION_MESSAGE, 0, 0 });
      targets.add(extInfo.value2, extInfo.value1);
   }

   _logic->injectMethodOverloadList(this, *scope.moduleScope,
      MethodHint::Sealed, genericMessage | FUNCTION_MESSAGE, methods,
      classScope.info.attributes, &targets, targetResolver, ClassAttribute::OverloadList);

   SyntaxTree classTree;
   SyntaxTreeWriter classWriter(classTree);

   // build the class tree
   classWriter.newNode(SyntaxKey::Root);
   classWriter.newNode(SyntaxKey::Class, extRef);

   SyntaxNode classNode = classWriter.CurrentNode();
   injectVirtualMultimethod(classNode, SyntaxKey::Method, scope, genericMessage | FUNCTION_MESSAGE, genericMessage,
      0, outputRef, Visibility::Public, true, true);

   classWriter.closeNode();
   classWriter.closeNode();

   generateMethodDeclaration(classScope, classNode.findChild(SyntaxKey::Method), false, false);
   classScope.save();

   BuildNode node = writer.CurrentNode();
   while (node != BuildKey::Root)
      node = node.parentNode();

   BuildTreeWriter nestedWriter(node);
   nestedWriter.newNode(BuildKey::Class, extRef);
   compileVMT(nestedWriter, classScope, classNode);
   nestedWriter.closeNode();

   return extRef;
}

ref_t Compiler :: mapExtension(BuildTreeWriter& writer, Scope& scope, MessageCallContext& context,
   ref_t objectRef, mssg_t& resolvedMessage, int& stackSafeAttr, bool withDebugInfo, bool singleDispatchMode)
{
   NamespaceScope* nsScope = Scope::getScope<NamespaceScope>(scope, Scope::ScopeLevel::Namespace);
   
   if (objectRef == 0) {
      objectRef = scope.moduleScope->buildins.superReference;
   }

   ref_t directExtensionRef = 0;
   if (context.templateArgCount > 0) {
      // auto generate extension template for explicitly defined strong-typed signature
      for (auto it = nsScope->extensionTemplates.getIt(context.weakMessage); !it.eof(); it = nsScope->extensionTemplates.nextIt(context.weakMessage, it)) {
         int extCounter = nsScope->outerExtensionList ? nsScope->outerExtensionList->count_int() : 0;

         if (singleDispatchMode && directExtensionRef) {
            singleDispatchMode = false;
         }

         directExtensionRef = _logic->resolveExtensionTemplateByTemplateArgs(*scope.moduleScope, this, *it,
            /**sScope->nsName, */context.templateArgCount, context.templateArgs, nsScope->outerExtensionList ? nsScope->outerExtensionList : &nsScope->extensions);

         // HOTFIX : merge outerExtensionList to extensions
         if (nsScope->outerExtensionList && nsScope->outerExtensionList->count_int() > extCounter) {
            mergeExtensionLists(&nsScope->extensions, nsScope->outerExtensionList);
         }
      }
   }
   else if (context.implicitSignatureRef) {
      // auto generate extension template for strong-typed signature
      for (auto it = nsScope->extensionTemplates.getIt(context.weakMessage); !it.eof(); it = nsScope->extensionTemplates.nextIt(context.weakMessage, it)) {
         _logic->resolveExtensionTemplate(*scope.moduleScope, this, *it,
            context.implicitSignatureRef/*, *nsScope->nsName*/, nsScope->outerExtensionList ? nsScope->outerExtensionList : &nsScope->extensions);
      }
   }

   if (singleDispatchMode && directExtensionRef && !context.implicitSignatureRef) {
      // HOTFIX : replace weak argument with a strong one
      directExtensionRef = scope.moduleScope->resolveWeakTemplateReferenceID(directExtensionRef);

      // for singleDispatchMode define implicitSignatureRef if not provided
      auto it = nsScope->extensions.getIt(context.weakMessage);
      while (!it.eof()) {
         decltype(auto) extInfo = *it;
         if (extInfo.value1 == directExtensionRef) {
            context.implicitSignatureRef = getArgumentSignature(scope.module, getSignature(scope.module, extInfo.value2));
         }

         it = nsScope->extensions.nextIt(context.weakMessage, it);
      }
   }

   // check extensions
   auto it = nsScope->extensions.getIt(context.weakMessage);
   if (!it.eof()) {
      // generate an extension signature
      ref_t            signatures[ARG_COUNT] = {};
      size_t           signatureLen = scope.module->resolveSignature(context.implicitSignatureRef, signatures);
      for (size_t i = signatureLen; i > 0; i--)
         signatures[i] = signatures[i - 1];

      signatures[0] = objectRef;
      signatureLen++;

      size_t argCount = getArgCount(context.weakMessage);
      while (signatureLen < argCount) {
         signatures[signatureLen] = scope.moduleScope->buildins.superReference;
         signatureLen++;
      }

      scope.module->mapSignature(signatures, signatureLen, false);
      resolvedMessage = 0;
      ref_t resolvedExtRef = 0;
      int resolvedStackSafeAttr = 0;
      int counter = 0;
      while (!it.eof()) {
         decltype(auto) extInfo = *it;
         ref_t targetRef = nsScope->resolveExtensionTarget(extInfo.value1);

         int extStackAttr = 0;
         if (MessagingLogic::isMessageCompatibleWithSignature(*scope.moduleScope, targetRef, extInfo.value2,
            signatures, signatureLen, extStackAttr))
         {
            if (!resolvedMessage) {
               resolvedMessage = extInfo.value2;
               resolvedExtRef = extInfo.value1;
               resolvedStackSafeAttr = extStackAttr;
            }
            else if (MessagingLogic::isSignatureCompatible(*scope.moduleScope, resolvedMessage, extInfo.value2)) {
               //NOTE : if the extension is more precise than the previous resolved one - use the new one
               resolvedMessage = extInfo.value2;
               resolvedExtRef = extInfo.value1;
            }
            else if (!MessagingLogic::isSignatureCompatible(*scope.moduleScope, extInfo.value2, resolvedMessage)) {
               // if they are incompatible - use dynamic resolving
               resolvedMessage = 0;
               break;
            }
         }
         counter++;

         it = nsScope->extensions.nextIt(context.weakMessage, it);
      }

      if (resolvedMessage) {
         if (counter > 1 && (context.implicitSignatureRef == 0 && getArgCount(context.weakMessage) > 1)) {
            // HOTFIX : does not resolve an ambigous extension for a weak message
            // excluding messages without arguments
         }
         else {
            // if we are lucky - use the resolved one
            stackSafeAttr = resolvedStackSafeAttr;

            return resolvedExtRef;
         }
      }

      // bad luck - we have to generate run-time extension dispatcher
      context.implicitSignatureRef = 0;
      ref_t extRef = nsScope->extensionDispatchers.get(context.weakMessage);
      if (extRef == INVALID_REF) {
         extRef = compileExtensionDispatcher(writer, *nsScope, context.weakMessage, 0, withDebugInfo);

         nsScope->extensionDispatchers.add(context.weakMessage, extRef);
      }

      resolvedMessage = context.weakMessage /*|=*/| FUNCTION_MESSAGE;

      return extRef;
   }

   return 0;
}

static inline SyntaxNode findMessageNode(SyntaxNode node)
{
   if (node == SyntaxKey::ResendDispatch) {
      node = node.findChild(SyntaxKey::MessageOperation);
   }
   return node.findChild(SyntaxKey::Message);
}

static inline SyntaxNode findFunctionNode(SyntaxNode node)
{
   if (node != SyntaxKey::Object)
      node = node.firstChild();
   
   SyntaxNode terminal = node.firstChild(SyntaxKey::TerminalMask);
   return terminal;
}

void Compiler::addBreakpoint(BuildTreeWriter& writer, SyntaxNode node, BuildKey bpKey)
{
   SyntaxNode terminal = node.firstChild(SyntaxKey::TerminalMask);

   SyntaxNode row = terminal.findChild(SyntaxKey::Row);
   SyntaxNode col = terminal.findChild(SyntaxKey::Column);
   if (row != SyntaxKey::None) {
      writer.newNode(bpKey);
      writer.appendNode(BuildKey::Row, row.arg.value);
      writer.appendNode(BuildKey::Column, col.arg.value);
      writer.closeNode();
   }
}

static inline bool invalidObjectMode(ObjectInfo info)
{
   switch (info.mode) {
      case TargetMode::None:
      case TargetMode::Conditional:
      case TargetMode::Weak:
         return false;
      default:
         return true;
   }
}

static inline bool isConditionalOp(SyntaxKey key)
{
   switch (key) {
   case SyntaxKey::EqualOperation:
   case SyntaxKey::NotEqualOperation:
   case SyntaxKey::LessOperation:
   case SyntaxKey::NotLessOperation:
   case SyntaxKey::GreaterOperation:
   case SyntaxKey::NotGreaterOperation:
      return true;
   default:
      return false;
   }
}

/*static inline SyntaxNode skipNestedExpression(SyntaxNode node)
{
   if (node == SyntaxKey::Expression) {
      SyntaxNode current = node.firstChild();
      while (current == SyntaxKey::Expression) {
         node = current;
         current = current.firstChild();
      }

      return node;
   }
   return node;
}*/

ObjectInfo Compiler::mapStringConstant(Scope& scope, SyntaxNode node)
{
   return { ObjectKind::StringLiteral, { V_STRING }, scope.module->mapConstant(node.identifier()) };
}

ObjectInfo Compiler::mapWideStringConstant(Scope& scope, SyntaxNode node)
{
   return { ObjectKind::WideStringLiteral, { V_WIDESTRING }, scope.module->mapConstant(node.identifier()) };
}

ObjectInfo Compiler::mapCharacterConstant(Scope& scope, SyntaxNode node)
{
   return { ObjectKind::CharacterLiteral, { V_WORD32 }, scope.module->mapConstant(node.identifier()) };
}

ObjectInfo Compiler::mapConstant(Scope& scope, SyntaxNode node)
{
   return { ObjectKind::ConstantLiteral, { V_WORD32 }, scope.module->mapConstant(node.identifier()) };
}

ObjectInfo Compiler::mapIntConstant(Scope& scope, SyntaxNode node, int radix)
{
   int integer = node.identifier().empty() ? 0 : StrConvertor::toInt(node.identifier(), radix);
   if (errno == ERANGE)
      scope.raiseError(errInvalidIntNumber, node);

   return { ObjectKind::IntLiteral, { V_INT32 }, ::mapIntConstant(scope.moduleScope, integer), integer };
}

ObjectInfo Compiler::mapUIntConstant(Scope& scope, SyntaxNode node, int radix)
{
   int integer = StrConvertor::toUInt(node.identifier(), radix);
   if (errno == ERANGE)
      scope.raiseError(errInvalidIntNumber, node);

   return { ObjectKind::IntLiteral, { V_INT32 }, ::mapUIntConstant(scope, integer), integer };
}

ObjectInfo Compiler::mapLongConstant(Scope& scope, SyntaxNode node, int radix)
{
   long long integer = 0;

   ustr_t val = node.identifier();
   if (val.endsWith("l")) {
      String<char, 50> tmp(val);
      tmp.truncate(tmp.length() - 1);

      integer = StrConvertor::toLong(tmp.str(), radix);
   }
   else integer = StrConvertor::toLong(node.identifier(), radix);

   if (errno == ERANGE)
      scope.raiseError(errInvalidIntNumber, node);

   return { ObjectKind::LongLiteral, { V_INT64 }, ::mapLongConstant(scope, integer) };
}

static inline bool defineFloat64Constant(ustr_t val, ModuleBase* module, ObjectInfo& retVal)
{
   double real = 0;

   if (val.endsWith("r")) {
      String<char, 50> tmp(val);
      tmp.truncate(tmp.length() - 1);

      real = StrConvertor::toDouble(tmp.str());
   }
   else real = StrConvertor::toDouble(val);
   if (errno == ERANGE)
      return false;

   retVal = { ObjectKind::Float64Literal, { V_FLOAT64 }, ::mapFloat64Const(module, real) };

   return true;
}

static inline bool defineFloat32Constant(ustr_t val, ModuleBase* module, ObjectInfo& retVal)
{
   float real = 0;

   if (val.endsWith("f")) {
      String<char, 50> tmp(val);
      tmp.truncate(tmp.length() - 1);

      real = StrConvertor::toFloat(tmp.str());
   }
   else return false;

   retVal = { ObjectKind::Float32Literal, { V_FLOAT32 }, ::mapFloat32Const(module, real) };

   return true;
}

ObjectInfo Compiler :: mapFloat64Or32Constant(Scope& scope, SyntaxNode node)
{
   ObjectInfo retVal = {};

   if (defineFloat32Constant(node.identifier(), scope.module, retVal)) {
      return retVal;
   }
   if (!defineFloat64Constant(node.identifier(), scope.module, retVal)) {
      scope.raiseError(errInvalidIntNumber, node);
   }

   return retVal;
}

ObjectInfo Compiler::mapMessageConstant(Scope& scope, SyntaxNode node, ref_t actionRef)
{
   pos_t argCount = 0;

   Interpreter interpreter(scope.moduleScope, _logic);
   ObjectInfo retVal = evalExpression(interpreter, scope, node.findChild(SyntaxKey::Expression), {});
   switch (retVal.kind) {
      case ObjectKind::IntLiteral:
         argCount = retVal.extra;
         break;
      default:
         scope.raiseError(errCannotEval, node);
         break;
   }

   mssg_t message = encodeMessage(actionRef, argCount, 0);
   IdentifierString messageName;
   ByteCodeUtil::resolveMessageName(messageName, scope.module, message);

   ref_t constRef = scope.module->mapConstant(*messageName);
   return { ObjectKind::MssgLiteral, { V_MESSAGE }, constRef };
}

ObjectInfo Compiler :: mapExtMessageConstant(Scope& scope, SyntaxNode node, ref_t actionRef, ref_t extension)
{
   pos_t argCount = 0;

   Interpreter interpreter(scope.moduleScope, _logic);
   ObjectInfo retVal = evalExpression(interpreter, scope, node.findChild(SyntaxKey::Expression), {});
   switch (retVal.kind) {
      case ObjectKind::IntLiteral:
         argCount = retVal.extra;
         break;
      default:
         scope.raiseError(errCannotEval, node);
         break;
   }

   mssg_t message = encodeMessage(actionRef, argCount, 0);

   if (argCount >= ARG_COUNT)
      scope.raiseError(errInvalidOperation, node);

   // NOTE : we need to increase the argument number to include the target
   message++;

   IdentifierString messageName;
   ByteCodeUtil::resolveMessageName(messageName, scope.module, message);

   size_t index = (*messageName).find('[');
   if (index == NOTFOUND_POS)
      scope.raiseError(errInvalidOperation, node);

   ustr_t extRefName = scope.moduleScope->resolveFullName(extension);
   messageName.insert(">", index);
   messageName.insert(extRefName, index);
   if (isWeakReference(extRefName)) {
      messageName.insert(scope.module->name(), index);
   }
   messageName.insert("<", index);

   ref_t constRef = scope.module->mapConstant(*messageName);

   ref_t constType = V_EXTMESSAGE64;
   switch (scope.moduleScope->ptrSize) {
      case 4:
         constType = V_EXTMESSAGE64;
         break;
      case 8:
         constType = V_EXTMESSAGE128;
         break;
      default:
         break;
   }

   return { ObjectKind::ExtMssgLiteral, { constType, extension }, constRef };
}

ObjectInfo Compiler::defineTerminalInfo(Scope& scope, SyntaxNode node, TypeInfo declaredTypeInfo, TerminalAttributes& terminalAttrs, bool& invalid, ExpressionAttribute attrs)
{
   ObjectInfo retVal = {};
   bool ignoreDuplicates = EAttrs::testAndExclude(attrs, ExpressionAttribute::IgnoreDuplicate);
   bool distributedMode = EAttrs::testAndExclude(attrs, ExpressionAttribute::DistributedForward);
   bool invalidForNonIdentifier = terminalAttrs.isAnySet() || distributedMode;

   switch (node.key) {
      case SyntaxKey::TemplateType:
      {
         TypeAttributes typeAttributes = {};
         TypeInfo typeInfo = resolveTypeAttribute(scope, node, typeAttributes, 
            EAttrs::test(attrs, EAttr::ReadOnly) ? TAttr::ConstMode : TAttr::None);
         retVal = { ObjectKind::Class, typeInfo, 0u };

         retVal = mapClassSymbol(scope, resolveStrongType(scope, retVal.typeInfo));
         break;
      }
      case SyntaxKey::globalreference:
         invalid = terminalAttrs.variableMode;
         retVal = scope.mapGlobal(node.identifier());
         break;
      case SyntaxKey::identifier:
      case SyntaxKey::reference:
         if (terminalAttrs.variableMode) {
            invalid = terminalAttrs.forwardMode;

            if (declareVariable(scope, node, declaredTypeInfo, ignoreDuplicates)) {
               retVal = scope.mapIdentifier(node.identifier(), node.key == SyntaxKey::reference,
                  attrs | ExpressionAttribute::Local);

               if (retVal.kind == ObjectKind::Unknown) {
                  MethodScope* methodScope = Scope::getScope<MethodScope>(scope, Scope::ScopeLevel::Method);
                  if (methodScope && methodScope->isYieldable()) {
                     // HOTFIX : it is a iterator method
                     retVal = scope.mapIdentifier(node.identifier(), node.key == SyntaxKey::reference,
                        attrs);
                  }
               }

               if (_trackingUnassigned && terminalAttrs.outRefOp) {
                  scope.markAsAssigned(retVal);
               }
            }
            else retVal = scope.mapIdentifier(node.identifier(), node.key == SyntaxKey::reference, attrs);
         }
         else if (terminalAttrs.forwardMode) {
            IdentifierString forwardName(FORWARD_PREFIX_NS, node.identifier());

            retVal = scope.mapIdentifier(*forwardName, true, attrs);
         }
         else if (distributedMode) {
            retVal = scope.mapDictionary(node.identifier(), node.key == SyntaxKey::reference, attrs | EAttr::StrongResolved);
            if (retVal.kind == ObjectKind::TypeList) {
               retVal.kind = ObjectKind::DistributedTypeList;
            }
            else return {};
         }
         else if (terminalAttrs.memberMode) {
            retVal = scope.mapMember(node.identifier());
         }
         else if (terminalAttrs.argMode) {
            retVal = scope.mapArgument(node.identifier());
         }
         else retVal = scope.mapIdentifier(node.identifier(), node.key == SyntaxKey::reference, attrs);

         if (terminalAttrs.refOp || terminalAttrs.outRefOp) {
            switch (retVal.kind) {
               case ObjectKind::LocalAddress:
                  retVal.typeInfo = { terminalAttrs.outRefOp ? V_OUTWRAPPER : V_WRAPPER, retVal.typeInfo.typeRef };
                  break;
               case ObjectKind::ParamAddress:
                  retVal.typeInfo = { terminalAttrs.outRefOp ? V_OUTWRAPPER : V_WRAPPER, retVal.typeInfo.typeRef };
                  break;
               case ObjectKind::Local:
                  retVal.kind = ObjectKind::RefLocal;
                  retVal.typeInfo = { terminalAttrs.outRefOp ? V_OUTWRAPPER : V_WRAPPER, retVal.typeInfo.typeRef };
                  break;
               case ObjectKind::ByRefParam:
               case ObjectKind::OutParam:
                  // allowing to pass by ref parameter directly
                  retVal.kind = ObjectKind::ParamReference;
                  retVal.typeInfo = { retVal.kind == ObjectKind::OutParam ? V_OUTWRAPPER : V_WRAPPER, retVal.typeInfo.typeRef };
                  break;
               case ObjectKind::OutParamAddress:
               case ObjectKind::ByRefParamAddress:
                  // allowing to pass by ref parameter directly
                  retVal.kind = ObjectKind::ParamAddress;
                  retVal.typeInfo = { retVal.kind == ObjectKind::OutParamAddress ? V_OUTWRAPPER : V_WRAPPER, retVal.typeInfo.typeRef };
                  //retVal.mode = TargetMode::UnboxingRequired;
                  break;
               default:
                  invalid = true;
                  break;
            }
         }
         break;
      case SyntaxKey::string:
      case SyntaxKey::interpolate:
         invalid = invalidForNonIdentifier;

         retVal = mapStringConstant(scope, node);
         break;
      case SyntaxKey::wide:
         invalid = invalidForNonIdentifier;

         retVal = mapWideStringConstant(scope, node);
         break;
      case SyntaxKey::character:
         invalid = invalidForNonIdentifier;

         retVal = mapCharacterConstant(scope, node);
         break;
      case SyntaxKey::integer:
         invalid = invalidForNonIdentifier;

         retVal = mapIntConstant(scope, node, 10);
         break;
      case SyntaxKey::hexinteger:
         invalid = invalidForNonIdentifier;

         retVal = mapUIntConstant(scope, node, 16);
         break;
      case SyntaxKey::longinteger:
         invalid = invalidForNonIdentifier;

         retVal = mapLongConstant(scope, node, 10);
         break;
      case SyntaxKey::real:
         invalid = invalidForNonIdentifier;

         retVal = mapFloat64Or32Constant(scope, node);
         break;
      case SyntaxKey::constant:
         invalid = invalidForNonIdentifier;

         retVal = mapConstant(scope, node);
         break;
      default:
         // to make compiler happy
         invalid = true;
         break;
   }

   if (EAttrs::test(attrs, EAttr::WeakOp)) {
      assert(retVal.mode == TargetMode::None);
      retVal.mode = TargetMode::Weak;
   }
   if (EAttrs::test(attrs, EAttr::ReferenceOp)) {
      assert(retVal.mode == TargetMode::None);
      retVal.mode = TargetMode::ReferenceOp;
   }

   return retVal;
}

void Compiler :: declareShortcut(NamespaceScope& scope, SyntaxNode node)
{
   SyntaxNode nameNode = node.findChild(SyntaxKey::Name);
   SyntaxNode identNode = nameNode.firstChild(SyntaxKey::TerminalMask);
   SyntaxNode postfix = node.findChild(SyntaxKey::InlineTemplate);

   ReferenceName name;
   ObjectInfo info = {};

   SyntaxNode current = node.findChild(SyntaxKey::GetExpression);
   if (current == SyntaxKey::GetExpression) {
      name.copy(nameNode.firstChild().identifier());

      current = current.firstChild().firstChild();
      if (current == SyntaxKey::Object && current.nextNode() == SyntaxKey::None) {
         info = mapObject(scope, current, EAttr::None);
      }
   }
   else if (current == SyntaxKey::None) {
      current = node.firstChild().nextNode();

      // generate an expected expression
      SyntaxTree exprTree;
      SyntaxTreeWriter exprWriter(exprTree);
      exprWriter.newNode(SyntaxKey::Root);
      while (current != SyntaxKey::None) {
         if (current != postfix) {
            SyntaxTree::copyNode(exprWriter, current, current != SyntaxKey::Name);
         }
         else break;

         current = current.nextNode();
      }
      exprWriter.closeNode();

      ReferenceName::copyProperName(name, identNode.identifier());

      info = mapObject(scope, exprTree.readRoot(), EAttr::None);
   }

   switch (info.kind) {
      case ObjectKind::ExternLibrary:
      case ObjectKind::Class:
         scope.shortcuts.add(*name, info);
         break;
      default:
         scope.raiseError(errInvalidOperation, node);
         break;
   }

   if (postfix != SyntaxKey::None) {
      ShortcutScope shortcutScope(&scope, info);

      declareShortcutMetaInfo(shortcutScope, node);
   }
}

ObjectInfo Compiler::mapTerminal(Scope& scope, SyntaxNode node, TypeInfo declaredTypeInfo, ExpressionAttribute attrs)
{
   bool externalOp = EAttrs::testAndExclude(attrs, ExpressionAttribute::Extern);
   bool newOp = EAttrs::testAndExclude(attrs, ExpressionAttribute::NewOp);
   bool castOp = EAttrs::testAndExclude(attrs, ExpressionAttribute::CastOp);
   bool probeMode = EAttrs::testAndExclude(attrs, ExpressionAttribute::ProbeMode);
   bool shortcutMode = EAttrs::testAndExclude(attrs, ExpressionAttribute::ShortcutMode);
   bool notNil = EAttrs::testAndExclude(attrs, ExpressionAttribute::NotNil);
   bool heapAllocated = EAttrs::testAndExclude(attrs, ExpressionAttribute::HeapAllocated);

   TerminalAttributes attributeMap = {
      EAttrs::testAndExclude(attrs, ExpressionAttribute::NewVariable),
      EAttrs::testAndExclude(attrs, ExpressionAttribute::Forward),
      EAttrs::testAndExclude(attrs, ExpressionAttribute::RefOp),
      EAttrs::testAndExclude(attrs, ExpressionAttribute::OutRefOp),
      EAttrs::testAndExclude(attrs, ExpressionAttribute::MssgNameLiteral),
      EAttrs::testAndExclude(attrs, ExpressionAttribute::Member),
      EAttrs::testAndExclude(attrs, ExpressionAttribute::ArgumentMode),
   };

   ObjectInfo retVal;
   bool invalid = false;
   if (externalOp) {
      ustr_t externLibName = scope.moduleScope->resolveImport(node.identifier());

      return { ObjectKind::ExternLibrary, {}, scope.module->mapConstant(externLibName), TargetMode::External};
   }
   else if (newOp || castOp) {
      if (node.key == SyntaxKey::identifier && EAttrs::testAndExclude(attrs, ExpressionAttribute::RetrievingType)) {
         auto varInfo = scope.mapIdentifier(node.identifier(), false, attrs | ExpressionAttribute::RetrievingType);
         if (varInfo.kind != ObjectKind::Unknown) {
            retVal = { ObjectKind::Class, varInfo.typeInfo, 0u, newOp ? TargetMode::Creating : TargetMode::Casting };
         }
         else return varInfo;
      }
      else {
         switch (node.key) {
            case SyntaxKey::TemplateType:
            case SyntaxKey::ArrayType:
            case SyntaxKey::Type:
            case SyntaxKey::NullableType:
            case SyntaxKey::identifier:
            case SyntaxKey::reference:
            {
               TypeAttributes typeAttributes = {};
               TAttr mode = EAttrs::test(attrs, EAttr::ReadOnly) ? TAttr::ConstMode : TAttr::None;
               if (EAttrs::test(attrs, EAttr::Class))
                  mode = mode | TAttr::LiteralName;

               TypeInfo typeInfo = resolveTypeAttribute(scope, node, typeAttributes, mode);

               retVal = { ObjectKind::Class, typeInfo, 0u, newOp ? TargetMode::Creating : TargetMode::Casting };
               if (CompilerLogic::isPrimitiveArrRef(retVal.typeInfo.typeRef) && newOp)
                  retVal.mode = TargetMode::CreatingArray;
               break;
            }
            case SyntaxKey::None:
               if (probeMode && newOp) {
                  retVal = { ObjectKind::Class, V_AUTO, 0u, TargetMode::Creating };
                  probeMode = false;
               }
               else invalid = true;
               break;
            default:
               invalid = true;
               break;
         }
      }
   }
   else if (attributeMap.mssgOp) {
      switch (node.key) {
         case SyntaxKey::identifier:
         {
            retVal = { EAttrs::test(attrs, EAttr::GetterMode) ? ObjectKind::PropertyNameLiteral  : ObjectKind::MssgNameLiteral, { V_MESSAGENAME },
               scope.module->mapAction(node.identifier(), 0, false) };
            break;
         }
         default:
            invalid = true;
            break;
      }
   }
   else if (node == SyntaxKey::Type && attributeMap.variableMode) {
      return { ObjectKind::Class, {}, declaredTypeInfo.typeRef };
   }
   else if (shortcutMode) {
      retVal = scope.newShortcut(node.identifier());
      if (retVal.kind == ObjectKind::Unknown)
         scope.raiseError(errDuplicatedDefinition, node);
   }
   else retVal = defineTerminalInfo(scope, node, declaredTypeInfo, attributeMap, invalid, attrs);

   if (invalid)
      scope.raiseError(errInvalidOperation, node);

   if (heapAllocated && isBoxingRequired(retVal, false))
      scope.raiseError(errHeapObjectRequired, node);

   if (probeMode)
      retVal.mode = TargetMode::Probe;

   if (notNil) {
      CodeScope* codeScope = Scope::getScope<CodeScope>(scope, Scope::ScopeLevel::Code);
      if (codeScope)
         codeScope->verifiedObjects.add(retVal);
   }

   return retVal;
}

static inline SyntaxNode retrieveTerminalOrType(SyntaxNode node)
{
   if (test((unsigned int)node.key, (unsigned int)SyntaxKey::TerminalMask))
      return node;

   SyntaxNode current = node.firstChild();
   SyntaxNode last = {};
   while (current != SyntaxKey::None) {
      if (test((unsigned int)current.key, (unsigned int)SyntaxKey::TerminalMask)) {
         last = current;
      }
      else if (current == SyntaxKey::ArrayType || current == SyntaxKey::Type || current == SyntaxKey::TemplateType || current == SyntaxKey::NullableType) {
         last = current;
      }

      current = current.nextNode();
   }

   return last;
}

ObjectInfo Compiler :: mapExprValue(Scope& scope, SyntaxNode node, ExpressionAttributes mode)
{
   SyntaxNode terminalNode = {};

   SyntaxNode current = node.firstChild();
   while (current == SyntaxKey::Expression)
      current = current.firstChild();

   if (current == SyntaxKey::Attribute) {
      if (!_logic->validateExpressionAttribute(current.arg.reference, mode))
         scope.raiseError(errInvalidHint, current);

      current = current.nextNode();
   }
   if (current == SyntaxKey::Object) {
      terminalNode = current.firstChild(SyntaxKey::TerminalMask);
   }

   ObjectInfo retVal = mapTerminal(scope, terminalNode, {}, mode.attrs);

   return retVal;
}

ObjectInfo Compiler::mapObject(Scope& scope, SyntaxNode node, ExpressionAttributes mode)
{
   SyntaxNode terminalNode = retrieveTerminalOrType(node);

   TypeInfo declaredTypeInfo = {};
   declareExpressionAttributes(scope, node, declaredTypeInfo, mode);
   if (mode.test(EAttr::Lookahead)) {
      if (mode.test(EAttr::NewVariable)) {
         return { ObjectKind::NewVariable, declaredTypeInfo, 0, 0 };
      }
      else if (mode.test(EAttr::MssgNameLiteral)) {
         if (declaredTypeInfo.typeRef) {
            SyntaxNode actionTerminal = terminalNode.findChild(SyntaxKey::identifier);
            if (actionTerminal != SyntaxKey::None) {
               return { ObjectKind::ExtMssgLiteral, { V_MESSAGE, declaredTypeInfo.typeRef },
                  scope.module->mapAction(actionTerminal.identifier(), 0, false) };
            }
         }
         else return { ObjectKind::MssgLiteral, { V_MESSAGE },
            scope.module->mapAction(terminalNode.identifier(), 0, false) };
      }
      return {};
   }
   if (terminalNode.nextNode() == SyntaxKey::TemplateArg && !EAttrs::test(mode.attrs, ExpressionAttribute::NewOp)) {
      scope.raiseError(errInvalidSyntax, node);
   }

   ObjectInfo retVal = mapTerminal(scope, terminalNode, declaredTypeInfo, mode.attrs);

   return retVal;
}

/*static inline bool isNormalConstant(ObjectInfo info)
{
   switch (info.kind) {
   case ObjectKind::StringLiteral:
      return true;
   default:
      return false;
   }
}*/

ObjectInfo Compiler::convertIntLiteral(Scope& scope, SyntaxNode node, ObjectInfo source, ref_t targetRef, bool ignoreError)
{
   bool invalid = false;
   switch (targetRef) {
      case V_UINT8:
         invalid = source.extra < 0 || source.extra > 255;
         break;
      case V_INT8:
         invalid = source.extra < INT8_MIN || source.extra > INT8_MAX;
         break;
      case V_INT16:
         invalid = source.extra < INT16_MIN || source.extra > INT16_MAX;
         break;
      case V_UINT16:
         invalid = source.extra < 0 || source.extra > 65535;
         break;
      case V_INT64:
         source.kind = ObjectKind::LongLiteral;
         break;
      case V_FLOAT64:
         source.kind = ObjectKind::Float64Literal;
         source.reference = mapFloat64Const(scope.module, source.extra);
         break;
      default:
         invalid = true;
         break;
   }

   if (invalid) {
      if (!ignoreError)
         scope.raiseError(errInvalidOperation, node);

      return {};
   }

   source.typeInfo = { targetRef };

   return source;
}

ref_t Compiler::mapConstantReference(Scope& ownerScope)
{
   ref_t nestedRef = 0;
   SymbolScope* owner = Scope::getScope<SymbolScope>(ownerScope, Scope::ScopeLevel::Symbol);
   if (owner) {
      nestedRef = owner->reference;
   }

   if (!nestedRef)
      nestedRef = ownerScope.moduleScope->mapAnonymous();

   return nestedRef;
}

static inline ref_t retrieveTypeRef(ModuleScopeBase& scope, ref_t reference)
{
   IdentifierString name(scope.module->resolveReference(reference));
   if ((*name).endsWith(CLASSCLASS_POSTFIX))
      name.truncate(name.length() - getlength(CLASSCLASS_POSTFIX));

   return scope.module->mapReference(*name);
}

ref_t Compiler::resolveTupleClass(Scope& scope, SyntaxNode node, ArgumentsInfo& items)
{
   IdentifierString tupleName(scope.module->resolveReference(scope.moduleScope->buildins.tupleTemplateReference));

   List<SyntaxNode> parameters({});

   // HOTFIX : generate a temporal template to pass the type
   SyntaxTree dummyTree;
   SyntaxTreeWriter dummyWriter(dummyTree);
   dummyWriter.newNode(SyntaxKey::Root);

   for (size_t i = 0; i < items.count(); i++) {
      ref_t typeRef = resolveStrongType(scope, items[i].typeInfo);
      if (!typeRef)
         typeRef = scope.moduleScope->buildins.superReference;

      dummyWriter.newNode(SyntaxKey::TemplateArg, typeRef);
      dummyWriter.newNode(SyntaxKey::Type);

      ustr_t referenceName = scope.moduleScope->module->resolveReference(typeRef);
      if (isWeakReference(referenceName)) {
         dummyWriter.appendNode(SyntaxKey::reference, referenceName);
      }
      else dummyWriter.appendNode(SyntaxKey::globalreference, referenceName);

      dummyWriter.closeNode();
      dummyWriter.closeNode();
   }

   dummyWriter.closeNode();

   SyntaxNode current = dummyTree.readRoot().firstChild();
   while (current == SyntaxKey::TemplateArg) {
      parameters.add(current);

      current = current.nextNode();
   }

   tupleName.append('#');
   tupleName.appendInt(items.count_int());

   ref_t templateReference = 0;
   if (isWeakReference(*tupleName)) {
      templateReference = scope.module->mapReference(*tupleName, true);
   }
   else templateReference = scope.moduleScope->mapFullReference(*tupleName, true);

   if (!templateReference)
      scope.raiseError(errInvalidOperation, node);

   return _templateProcessor->generateClassTemplate(*scope.moduleScope,
      templateReference, parameters, false, nullptr);
}

static inline bool checkTerminalCoords(SyntaxNode node)
{
   SyntaxNode terminal = node.firstChild(SyntaxKey::TerminalMask);

   return terminal.existChild(SyntaxKey::Row);
}

static inline SyntaxNode findObjectNode(SyntaxNode node)
{
   if (node == SyntaxKey::CodeBlock) {
      // HOTFIX : to prevent double breakpoint
      return {};
   }
   SyntaxNode current = node.firstChild();
   while (current != SyntaxKey::None) {
      switch (current.key) {
      case SyntaxKey::Object:
         if (checkTerminalCoords(current))
            return current;
         break;
      default:
      {
         SyntaxNode objectNode = findObjectNode(current);
         if (objectNode != SyntaxKey::None)
            return objectNode;

         break;
      }
      }

      current = current.nextNode();
   }

   return {};
}

static inline TypeInfo resolveRetOutput(Compiler::CodeScope& codeScope, bool& autoMode)
{
   TypeInfo outputInfo = {};
   if (codeScope.isByRefHandler()) {
      ObjectInfo byRefTarget = codeScope.mapByRefReturnArg();

      outputInfo = byRefTarget.typeInfo;
   }
   else outputInfo = codeScope.getOutputInfo();

   if (outputInfo.typeRef == V_AUTO) {
      autoMode = true;
      outputInfo = {};
   }

   return outputInfo;
}

//ObjectInfo Compiler :: compileRetConstant(BuildTreeWriter& writer, CodeScope& codeScope, SyntaxNode node, ExpressionAttribute mode)
//{
//   MethodScope* methodScope = Scope::getScope<MethodScope>(codeScope, Scope::ScopeLevel::Method);
//   if (methodScope && methodScope->isYieldable())
//      codeScope.raiseError(errInvalidOperation, node);
//
//   bool autoMode = false;
//   TypeInfo outputInfo = resolveRetOutput(codeScope, autoMode);
//
//   Interpreter interpreter(codeScope.moduleScope, _logic);
//   ObjectInfo retVal = evalExpression(interpreter, codeScope, node.firstChild(SyntaxKey::ScopeMask), outputInfo, true);
//   if (retVal.kind != ObjectKind::Unknown) {
//      Expression expression(this, codeScope, writer, !EAttrs::test(mode, EAttr::NoDebugInfo), nullptr);
//
//      retVal = expression.handleReturning(node, retVal, mode, codeScope.isByRefHandler(),
//         codeScope.isNillableOutput(), outputInfo);
//
//      return retVal;
//   }
//
//   return compileRetExpression(writer, codeScope, node, mode);
//}

ObjectInfo Compiler :: compileRetExpression(BuildTreeWriter& writer, CodeScope& codeScope, SyntaxNode node, ExpressionAttribute mode)
{
   ObjectInfo retVal = {};

   Expression expression(this, codeScope, writer, !EAttrs::test(mode, EAttr::NoDebugInfo), nullptr);

   MethodScope* methodScope = Scope::getScope<MethodScope>(codeScope, Scope::ScopeLevel::Method);
   if (methodScope && methodScope->isYieldable()) {
      StatemachineClassScope* smScope = Scope::getScope<StatemachineClassScope>(codeScope, Scope::ScopeLevel::Statemachine);
      assert(smScope != nullptr);
      if (smScope->asyncMode) {
         expression.compileAsyncOperation(node, smScope->typeRef, true, true, true);

         retVal = { ObjectKind::Singleton, { codeScope.moduleScope->branchingInfo.typeRef }, codeScope.moduleScope->branchingInfo.falseRef };
         expression.writeObjectInfo(retVal);

         writer.appendNode(BuildKey::goingToEOP);
      }
      else codeScope.raiseError(errInvalidOperation, node);
   }
   else {
      bool autoMode = false;
      TypeInfo outputInfo = resolveRetOutput(codeScope, autoMode);

      retVal = expression.compileReturning(node, mode, outputInfo);

      if (autoMode)
         outputInfo.typeRef = resolveStrongType(codeScope, retVal.typeInfo);
   }

   codeScope.withRetStatement = true;

   return retVal;
}

ObjectInfo Compiler::compileRootExpression(BuildTreeWriter& writer, CodeScope& codeScope, SyntaxNode node, ExpressionAttribute mode)
{
   ArgumentsInfo updatedOuterArgs;
   Expression expression(this, codeScope, writer, !EAttrs::test(mode, EAttr::NoDebugInfo), &updatedOuterArgs);

   ObjectInfo retVal = expression.compileRoot(node, mode | EAttr::Root);

   if (EAttrs::test(mode, EAttr::RetValExpected)) {
      retVal = expression.unboxArguments(retVal, false);
   }
   else expression.unboxArguments({}, false);

   return retVal;
}

void Compiler::saveFrameAttributes(BuildTreeWriter& writer, Scope& scope, pos_t reserved, pos_t reservedN)
{
   reserved = align(reserved, scope.moduleScope->stackAlignment);
   reservedN = align(reservedN, scope.moduleScope->rawStackAlignment);

   if (reserved)
      writer.appendNode(BuildKey::Reserved, reserved);

   if (reservedN > 0)
      writer.appendNode(BuildKey::ReservedN, reservedN);
}

bool Compiler::compileSymbolConstant(SymbolScope& scope, ObjectInfo retVal)
{
   ref_t constRef = generateConstant(scope, retVal, scope.reference, false);
   if (constRef) {
      switch (retVal.kind) {
         case ObjectKind::Singleton:
            scope.info.symbolType = SymbolType::Singleton;
            scope.info.valueRef = retVal.reference;

            break;
         case ObjectKind::StringLiteral:
         case ObjectKind::WideStringLiteral:
         case ObjectKind::Float64Literal:
         case ObjectKind::Float32Literal:
         case ObjectKind::LongLiteral:
            scope.info.symbolType = SymbolType::Constant;
            scope.info.valueRef = constRef;
            break;
         case ObjectKind::IntLiteral:
            scope.info.symbolType = SymbolType::Constant;
            scope.info.valueRef = constRef;
            break;
         case ObjectKind::Constant:
            scope.info.symbolType = SymbolType::Constant;
            scope.info.valueRef = retVal.reference;
            break;
         case ObjectKind::ConstArray:
            scope.info.symbolType = SymbolType::ConstantArray;
            scope.info.valueRef = retVal.reference;
            break;
         default:
            assert(false);
            break;
      }
      scope.info.typeRef = resolveStrongType(scope, retVal.typeInfo);

      return true;
   }
   else return false;
}

void Compiler::compileSymbol(BuildTreeWriter& writer, SymbolScope& scope, SyntaxNode node)
{
   scope.load();

   if (scope.info.typeRef) {
      SyntaxNode typeNode = node.findChild(SyntaxKey::Type, SyntaxKey::ArrayType, SyntaxKey::TemplateType, SyntaxKey::NullableType);
      if (typeNode != SyntaxKey::None) {
         bool isConst = scope.info.symbolType == SymbolType::ConstantArray || scope.info.symbolType == SymbolType::Constant;
         resolveStrongTypeAttribute(scope, typeNode, isConst ? TAttr::ConstMode : TAttr::None);
      }
      else validateType(scope, scope.info.typeRef, node, false);
   }

   writer.newNode(BuildKey::Symbol, node.arg.reference);

   NamespaceScope* ns = Scope::getScope<NamespaceScope>(scope, Scope::ScopeLevel::Namespace);
   writer.appendNode(BuildKey::Path, *ns->sourcePath);

   writer.newNode(BuildKey::Tape);
   switch (scope.type) {
      case SymbolKind::Static:
         writer.appendNode(BuildKey::OpenStatic, node.arg.reference);
         break;
      case SymbolKind::ThreadVar:
         writer.appendNode(BuildKey::OpenThreadVar, node.arg.reference);
         break;
      default:
         break;
   }

   writer.appendNode(BuildKey::OpenFrame);

   SyntaxNode bodyNode = node.findChild(SyntaxKey::GetExpression);

   EAttr mode = ExpressionAttribute::RootSymbol;
   if (scope.info.symbolType == SymbolType::Constant)
      mode = mode | ExpressionAttribute::ConstantExpr;

   Expression expression(this, scope, writer);
   ObjectInfo retVal = expression.compileSymbolRoot(bodyNode, mode, scope.info.typeRef);

   writer.appendNode(BuildKey::CloseFrame);

   switch (scope.type) {
      case SymbolKind::Static:
         writer.appendNode(BuildKey::CloseStatic, node.arg.reference);
         break;
      case SymbolKind::ThreadVar:
         writer.appendNode(BuildKey::CloseThreadVar, node.arg.reference);
         break;
      default:
         break;
   }

   writer.appendNode(BuildKey::Exit);

   writer.closeNode();
   saveFrameAttributes(writer, scope, scope.reserved1 + scope.reservedArgs, scope.reserved2);
   writer.closeNode();

   // create constant if required
   if (scope.info.symbolType == SymbolType::Constant) {
      if (!compileSymbolConstant(scope, retVal))
         scope.raiseError(errInvalidOperation, node);
   }

   if (_logic->isLessAccessible(*scope.moduleScope, scope.visibility, scope.info.typeRef))
      scope.raiseWarning(WARNING_LEVEL_1, wrnLessAccessible, node);

   scope.save();
}

void Compiler::compileClassSymbol(BuildTreeWriter& writer, ClassScope& scope)
{
   writer.newNode(BuildKey::Symbol, scope.reference);

   writer.appendNode(BuildKey::NoDebugInfo);

   writer.newNode(BuildKey::Tape);
   writer.appendNode(BuildKey::OpenFrame);
   ObjectInfo retVal(ObjectKind::Class, { scope.info.header.classRef }, scope.reference, 0);

   Expression expression(this, scope, writer);
   expression.writeObjectInfo(retVal);
   writer.appendNode(BuildKey::CloseFrame);
   writer.appendNode(BuildKey::Exit);
   writer.closeNode();

   writer.closeNode();

   if (scope.info.attributes.exist({ 0, ClassAttribute::RuntimeLoadable })) {
      SymbolInfo symbolInfo = {};
      symbolInfo.loadableInRuntime = true;

      // save class meta data
      MemoryWriter metaWriter(scope.module->mapSection(scope.reference | mskMetaSymbolInfoRef, false), 0);
      symbolInfo.save(&metaWriter);
   }
}

void Compiler :: injectSpecialArgumentInfo(BuildTreeWriter& writer, MethodScope& scope)
{
   BuildNode argInfoNode = writer.CurrentNode().findChild(BuildKey::ArgumentsInfo);
   BuildTreeWriter argWriter(argInfoNode);

   writeMethodDebugInfo(argWriter, scope, false, true);
}

void Compiler::beginMethod(BuildTreeWriter& writer, MethodScope& scope, SyntaxNode node, BuildKey scopeKey, bool withDebugInfo)
{
   writer.newNode(scopeKey, scope.message);

   if (withDebugInfo) {
      SyntaxNode pathNode = node.findChild(SyntaxKey::SourcePath);
      if (pathNode != SyntaxKey::None)
         writer.appendNode(BuildKey::Path, pathNode.identifier());

      writer.newNode(BuildKey::Tape);

      writer.newNode(BuildKey::ArgumentsInfo);
      writeMethodDebugInfo(writer, scope, !scope.functionMode || scope.constructorMode, false);
      writer.closeNode();

      writeMessageInfo(writer, scope);
   }
   else writer.newNode(BuildKey::Tape);
}

void Compiler::endMethod(BuildTreeWriter& writer, MethodScope& scope)
{
   writer.appendNode(BuildKey::Exit);
   writer.closeNode();

   saveFrameAttributes(writer, scope, scope.reserved1 + scope.reservedArgs, scope.reserved2);

   writer.closeNode();
}

void Compiler :: addVariableInfo(BuildNode node, Scope& scope, ustr_t name, Parameter& localInfo)
{
   ModuleScopeBase* moduleScope = scope.moduleScope;

   bool embeddableArray = false;
   if (localInfo.typeInfo.typeRef) {
      ref_t typeRef = localInfo.typeInfo.typeRef;

      if (localInfo.typeInfo.isPrimitive() && localInfo.typeInfo.elementRef)
         typeRef = resolvePrimitiveType(*scope.moduleScope, localInfo.typeInfo, false);

      embeddableArray = _logic->isEmbeddableArray(*scope.moduleScope, typeRef);
      if (embeddableArray && localInfo.size > 0) {
         node.appendChild(BuildKey::BinaryArray, localInfo.offset)
            .appendChild(BuildKey::Size, localInfo.size);
      }
   }

   if (localInfo.size > 0) {
      if (embeddableArray) {
         if (_logic->isCompatible(*moduleScope,
            { V_INT8 }, { localInfo.typeInfo.elementRef }, CompatibleMode::None))
         {
            BuildNode varNode = node.appendChild(BuildKey::ByteArrayAddress, name);
            varNode.appendChild(BuildKey::StackIndex, localInfo.offset);
         }
         else if (_logic->isCompatible(*moduleScope,
            { V_UINT8 }, { localInfo.typeInfo.elementRef }, CompatibleMode::None))
         {
            BuildNode varNode = node.appendChild(BuildKey::ByteArrayAddress, name);
            varNode.appendChild(BuildKey::StackIndex, localInfo.offset);
         }
         else if (_logic->isCompatible(*moduleScope,
            { V_INT16 }, { localInfo.typeInfo.elementRef }, CompatibleMode::None))
         {
            BuildNode varNode = node.appendChild(BuildKey::ShortArrayAddress, name);
            varNode.appendChild(BuildKey::StackIndex, localInfo.offset);
         }
         else if (_logic->isCompatible(*moduleScope,
            { V_INT32 }, { localInfo.typeInfo.elementRef }, CompatibleMode::None))
         {
            BuildNode varNode = node.appendChild(BuildKey::IntArrayAddress, name);
            varNode.appendChild(BuildKey::StackIndex, localInfo.offset);
         }
      }
      else if (localInfo.typeInfo.typeRef == moduleScope->buildins.intReference) {
         BuildNode varNode = node.appendChild(BuildKey::IntVariableAddress, name);
         varNode.appendChild(BuildKey::StackIndex, localInfo.offset);
      }
      else if (localInfo.typeInfo.typeRef == moduleScope->buildins.uintReference) {
         BuildNode varNode = node.appendChild(BuildKey::UIntVariableAddress, name);
         varNode.appendChild(BuildKey::StackIndex, localInfo.offset);
      }
      else if (localInfo.typeInfo.typeRef == moduleScope->buildins.int8Reference) {
         BuildNode varNode = node.appendChild(BuildKey::IntVariableAddress, name);
         varNode.appendChild(BuildKey::StackIndex, localInfo.offset);
      }
      else if (localInfo.typeInfo.typeRef == moduleScope->buildins.uint8Reference) {
         BuildNode varNode = node.appendChild(BuildKey::IntVariableAddress, name);
         varNode.appendChild(BuildKey::StackIndex, localInfo.offset);
      }
      else if (localInfo.typeInfo.typeRef == moduleScope->buildins.shortReference) {
         BuildNode varNode = node.appendChild(BuildKey::IntVariableAddress, name);
         varNode.appendChild(BuildKey::StackIndex, localInfo.offset);
      }
      else if (localInfo.typeInfo.typeRef == moduleScope->buildins.longReference) {
         BuildNode varNode = node.appendChild(BuildKey::LongVariableAddress, name);
         varNode.appendChild(BuildKey::StackIndex, localInfo.offset);
      }
      else if (localInfo.typeInfo.typeRef == moduleScope->buildins.realReference) {
         BuildNode varNode = node.appendChild(BuildKey::RealVariableAddress, name);
         varNode.appendChild(BuildKey::StackIndex, localInfo.offset);
      }
      else if (_logic->isCompatible(*moduleScope,
         { V_INT32 }, { localInfo.typeInfo.typeRef }, CompatibleMode::None))
      {
         BuildNode varNode = node.appendChild(BuildKey::IntVariableAddress, name);
         varNode.appendChild(BuildKey::StackIndex, localInfo.offset);
      }
      else if (_logic->isCompatible(*moduleScope,
         { V_INT64 }, { localInfo.typeInfo.typeRef }, CompatibleMode::None))
      {
         BuildNode varNode = node.appendChild(BuildKey::LongVariableAddress, name);
         varNode.appendChild(BuildKey::StackIndex, localInfo.offset);
      }
      else {
         BuildNode varNode = node.appendChild(BuildKey::VariableAddress, name);
         varNode.appendChild(BuildKey::StackIndex, localInfo.offset);

         ustr_t className = moduleScope->module->resolveReference(localInfo.typeInfo.typeRef);
         if (isWeakReference(className)) {
            IdentifierString fullName(scope.module->name());
            fullName.append(className);

            varNode.appendChild(BuildKey::ClassName, *fullName);
         }
         else varNode.appendChild(BuildKey::ClassName, className);
      }
   }
   else {
      BuildNode varNode = node.appendChild(BuildKey::Variable, name);
      varNode.appendChild(BuildKey::StackIndex, localInfo.offset);
   }
}


void Compiler :: injectVariablesInfo(BuildNode node, CodeScope& codeScope)
{
   for (auto it = codeScope.locals.start(); !it.eof(); ++it) {
      decltype(auto) localInfo = *it;
      addVariableInfo(node, codeScope, it.key(), localInfo);
   }
}

ObjectInfo Compiler :: compileCode(BuildTreeWriter& writer, CodeScope& codeScope, SyntaxNode node, bool closureMode, bool noDebugInfoMode)
{
   ObjectInfo retVal = {};
   ObjectInfo exprRetVal = {};

   // variable declaration node
   BuildNode variableNode = {};
   if (!noDebugInfoMode) {
      writer.newNode(BuildKey::VariableInfo);
      variableNode = writer.CurrentNode();
      writer.closeNode();
   }

   EAttr mode = closureMode ? EAttr::RetValExpected : EAttr::None;
   if (noDebugInfoMode)
      mode = mode | EAttr::NoDebugInfo;

   SyntaxNode current = node.firstChild();
   while (current != SyntaxKey::None) {
      switch (current.key) {
         case SyntaxKey::Expression:
            exprRetVal = compileRootExpression(writer, codeScope, current, mode);
            break;
         case SyntaxKey::ReturnExpression:
            exprRetVal = retVal = compileRetExpression(writer, codeScope, current,
               noDebugInfoMode ? EAttr::NoDebugInfo : EAttr::None);
            break;
         case SyntaxKey::CodeBlock:
         {
            bool autoGenerated = current.existChild(SyntaxKey::Autogenerated);

            if (!noDebugInfoMode && autoGenerated) {
               writer.appendNode(BuildKey::OpenStatement);
               addBreakpoint(writer, findObjectNode(current.firstChild()), BuildKey::Breakpoint);
            }

            CodeScope subScope(&codeScope);
            exprRetVal = compileCode(writer, subScope, current, false, autoGenerated || noDebugInfoMode);
            subScope.syncStack(&codeScope);

            if (!noDebugInfoMode && autoGenerated)
               writer.appendNode(BuildKey::EndStatement);
            break;
         }
         case SyntaxKey::EOP:
            if(!noDebugInfoMode)
               addBreakpoint(writer, current, BuildKey::EOPBreakpoint);
            break;
         case SyntaxKey::ElseIfCondStatement:
         case SyntaxKey::CondStatement:
            if (!evalCondStatement(codeScope, current)) {
               skipCondStatement(current);
               continue;
            }
            break;
         case SyntaxKey::ElseCondStatement:
            skipCondStatement(current);
            break;
         default:
            break;
      }

      current = current.nextNode();
   }

   if (!noDebugInfoMode)
      injectVariablesInfo(variableNode, codeScope);

   // NOTE : in the closure mode the last statement is the closure result
   return closureMode ? exprRetVal : retVal;
}

void Compiler::warnOnUnassignedLocal(/*SyntaxNode node, */CodeScope& scope, int level)
{
   SyntaxNode current = scope.localNodes.get(level);

   if (current != SyntaxKey::None)
      scope.raiseWarning(WARNING_LEVEL_3, wrnUnassignedVariable, current);
}

void Compiler::warnOnUnassignedParameter(SyntaxNode node, Scope& scope, ustr_t name)
{
   SyntaxNode current = node.firstChild();
   while (current != SyntaxKey::None) {
      if (current == SyntaxKey::Parameter
         && current.findChild(SyntaxKey::Name).findChild(SyntaxKey::identifier).identifier().compare(name))
      {
         scope.raiseWarning(WARNING_LEVEL_3, wrnUnassignedVariable, current);

         break;
      }

      current = current.nextNode();
   }
}

ObjectInfo Compiler :: mapConstructorTarget(MethodScope& scope)
{
   ObjectInfo classSymbol = mapClassSymbol(scope, scope.getClassRef());

   return { ObjectKind::ConstructorSelf, classSymbol.typeInfo, scope.selfLocal, classSymbol.reference };
}

void Compiler :: injectLocalLoadingForYieldMethod(BuildTreeWriter& writer, ClassScope* classScope, CodeScope& codeScope)
{
   StatemachineClassScope* smScope = Scope::getScope<StatemachineClassScope>(*classScope, Scope::ScopeLevel::Statemachine);

   BuildTree tmp;
   BuildTreeWriter tmpWriter(tmp);
   tmpWriter.newNode(BuildKey::Root);

   Expression expression(this, codeScope, tmpWriter, false, nullptr);
   for (auto local_it = smScope->localMappings.start(); !local_it.eof(); ++local_it) {
      bool dummy = false;
      expression.compileAssigningOp({ ObjectKind::Local, (ref_t)local_it.key() }, { ObjectKind::Field, (ref_t)*local_it }, dummy);
   }

   tmpWriter.closeNode();

   BuildTree::injectChildren(writer, tmp.readRoot());
}

void Compiler :: compileMethodCode(BuildTreeWriter& writer, ClassScope* classScope, MethodScope& scope, CodeScope& codeScope,
   SyntaxNode node, bool newFrame, bool withDebugInfo)
{
   if (!newFrame) {
      if (scope.checkHint(MethodHint::Multimethod)) {
         compileMultidispatch(writer, codeScope, *classScope, node, false);
      }

      // new stack frame
      writer.appendNode(BuildKey::OpenFrame);
      newFrame = true;
   }

   // stack should contains current self reference
   // the original message should be restored if it is a generic method
   scope.selfLocal = codeScope.newLocal();
   writer.appendNode(BuildKey::Assigning, scope.selfLocal);

   if (scope.isYieldable()) {
      StatemachineClassScope* smScope = Scope::getScope<StatemachineClassScope>(*classScope, Scope::ScopeLevel::Statemachine);

      Expression expression(this, codeScope, writer, withDebugInfo, nullptr);

      // reserve the place for the next step
      int offset = allocateLocalAddress(codeScope, sizeof(addr_t), false);

      // mark the place to inject the local loading
      writer.newBookmark();

      ObjectInfo contextField = smScope->mapContextField();

      expression.writeObjectInfo(contextField);
      writer.appendNode(BuildKey::LoadingStackDump);

      writer.appendNode(BuildKey::YieldDispatch, offset);
   }
   if (scope.isGeneric()) {
      scope.messageLocalAddress = allocateLocalAddress(codeScope, sizeof(mssg_t), false);
      writer.appendNode(BuildKey::SavingIndex, scope.messageLocalAddress);
   }

   ObjectInfo retVal = { };

   SyntaxNode bodyNode = node.firstChild(SyntaxKey::ScopeMask);
   switch (bodyNode.key) {
      case SyntaxKey::CodeBlock:
         retVal = compileCode(writer, codeScope, bodyNode, scope.closureMode, !withDebugInfo);
         break;
      case SyntaxKey::ReturnExpression:
         /*if (scope.checkHint(MethodHint::Constant)) {
            retVal = compileRetConstant(writer, codeScope, bodyNode, withDebugInfo ? EAttr::None : EAttr::NoDebugInfo);
         }
         else */retVal = compileRetExpression(writer, codeScope, bodyNode, withDebugInfo ? EAttr::None : EAttr::NoDebugInfo);
         break;
      case SyntaxKey::ResendDispatch:
         retVal = compileResendCode(writer, codeScope,
            scope.constructorMode ? mapConstructorTarget(scope) : scope.mapSelf(),
            bodyNode, withDebugInfo);

         if (codeScope.isByRefHandler() && retVal.kind != ObjectKind::Unknown) {
            Expression expression(this, codeScope, writer, withDebugInfo, nullptr);

            expression.compileAssigning(node, codeScope.mapByRefReturnArg(), retVal);
         }
         else if (scope.info.outputRef != 0 && !scope.constructorMode) {
            Expression expression(this, codeScope, writer, withDebugInfo, nullptr);

            expression.compileConverting(node, retVal, scope.info.outputRef,
               scope.checkHint(MethodHint::Stacksafe));
         }
         break;
      case SyntaxKey::Redirect:
         retVal = compileRedirect(writer, codeScope, bodyNode, scope.info.outputRef, withDebugInfo);
         break;
      default:
         break;
   }

   if (_trackingUnassigned) {
      // warn if the variable was not assigned
      for (auto it = codeScope.locals.start(); !it.eof(); ++it) {
         if ((*it).unassigned) {
            if ((*it).size > 0) {
               warnOnUnassignedLocal(/*node, */codeScope, -(*it).offset);
            }
            else warnOnUnassignedLocal(/*node, */codeScope, (*it).offset);
         }
      }
   }

   if (scope.isYieldable()) {
      // we have to inject the variable loading code here
      injectLocalLoadingForYieldMethod(writer, classScope, codeScope);
      writer.removeBookmark();

      Expression expression(this, codeScope, writer, false, nullptr);

      expression.writeObjectInfo({ ObjectKind::Singleton, { scope.moduleScope->branchingInfo.typeRef }, scope.moduleScope->branchingInfo.falseRef });
   }
   // if the method returns itself
   else if (retVal.kind == ObjectKind::Unknown && !codeScope.withRetStatement) {
      Expression expression(this, codeScope, writer, withDebugInfo, nullptr);

      // NOTE : extension should re
      retVal = scope.mapSelf(!scope.isExtension);
      if (codeScope.isByRefHandler()) {
         expression.compileAssigning(node, codeScope.mapByRefReturnArg(), retVal);
      }
      else {
         expression.compileConverting(node, retVal, scope.info.outputRef,
            scope.checkHint(MethodHint::Stacksafe));
      }
   }

   writer.appendNode(BuildKey::CloseFrame);

   if (scope.checkHint(MethodHint::Constant)) {
      ref_t constRef = generateConstant(scope, retVal, 0);
      if (constRef) {
         classScope->addRefAttribute(scope.message, ClassAttribute::ConstantMethod, constRef);

         classScope->save();
      }
      else scope.raiseError(errInvalidConstAttr, node);
   }
}

void Compiler::compileInitializerMethod(BuildTreeWriter& writer, MethodScope& scope, SyntaxNode classNode)
{
   beginMethod(writer, scope, classNode, BuildKey::Method, false);

   CodeScope codeScope(&scope);

   // new stack frame
   writer.appendNode(BuildKey::OpenFrame);

   // stack should contains current self reference
   // the original message should be restored if it is a generic method
   scope.selfLocal = codeScope.newLocal();
   writer.appendNode(BuildKey::Assigning, scope.selfLocal);

   SyntaxNode current = classNode.firstChild();
   while (current != SyntaxKey::None) {
      if (current == SyntaxKey::AssignOperation) {
         compileRootExpression(writer, codeScope, current, EAttr::None);
      }
      current = current.nextNode();
   }

   codeScope.syncStack(&scope);

   writer.appendNode(BuildKey::CloseFrame);

   endMethod(writer, scope);
}

void Compiler::compileStaticInitializerMethod(BuildTreeWriter& writer, ClassScope& scope, SyntaxNode node)
{
   BuildNode buildNode = writer.CurrentNode();
   while (buildNode != BuildKey::Root)
      buildNode = buildNode.parentNode();

   BuildTreeWriter nestedWriter(buildNode);

   nestedWriter.newNode(BuildKey::Symbol, node.arg.reference);

   nestedWriter.newNode(BuildKey::Tape);
   nestedWriter.appendNode(BuildKey::OpenFrame);

   SymbolScope symbolScope(&scope, 0, scope.visibility, scope.withDebugInfo);

   SyntaxNode current = node.firstChild();
   while (current != SyntaxKey::None) {
      if (current == SyntaxKey::AssignOperation) {
         Expression expression(this, symbolScope, nestedWriter);

         expression.compileRoot(current, EAttr::None);

         expression.scope.syncStack();
      }
      current = current.nextNode();
   }

   // call the static constructor if available
   if (scope.withStaticConstructor) {
      Expression expression(this, scope, nestedWriter);
      MessageCallOp callOp(&expression, node, mapClassSymbol(scope, scope.reference), false, false);
      callOp.initOp(scope.moduleScope->buildins.static_init_message, EAttr::None);

      ArgumentsInfo args;
      MessageResolution resolution = { true, scope.moduleScope->buildins.static_init_message };
      callOp.compile(resolution, args, EAttr::None);

      expression.scope.syncStack();
   }

   nestedWriter.appendNode(BuildKey::CloseFrame);
   nestedWriter.appendNode(BuildKey::Exit);

   nestedWriter.closeNode();
   saveFrameAttributes(nestedWriter, symbolScope, symbolScope.reserved1 + symbolScope.reservedArgs, symbolScope.reserved2);
   nestedWriter.closeNode();
}

void Compiler :: compileAbstractMethod(BuildTreeWriter& writer, MethodScope& scope, SyntaxNode node, bool abstractMode)
{
   SyntaxNode current = node.firstChild(SyntaxKey::MemberMask);
   if (current.key == SyntaxKey::WithoutBody) {
      // NOTE : abstract method should not have a body
      if (!abstractMode)
         scope.raiseError(errNotAbstractClass, node);
   }
   else scope.raiseError(errAbstractMethodCode, node);

   writer.newNode(BuildKey::AbstractMethod, scope.message);
   writer.closeNode();

   if (scope.info.byRefHandler) {
      writer.newNode(BuildKey::AbstractMethod, scope.info.byRefHandler);
      writer.closeNode();
   }
}

static inline bool isIndexedOp(ClassInfo& info, mssg_t message)
{
   auto mi = info.methods.get(message);

   return MethodInfo::checkHint(mi, MethodHint::Indexed);
}

void Compiler :: compileMultidispatch(BuildTreeWriter& writer, CodeScope& scope, ClassScope& classScope,
   SyntaxNode node, bool implicitMode)
{
   mssg_t message = scope.getMessageID();

   BuildKey op = BuildKey::DispatchingOp;
   ref_t    opRef = classScope.info.attributes.get({ message, ClassAttribute::OverloadList });
   if (!opRef)
      scope.raiseError(errIllegalOperation, node);

   if (test(classScope.info.header.flags, elSealed) || scope.isSealedMethod()) {
      op = BuildKey::SealedDispatchingOp;
   }

   writer.newNode(op, opRef);
   writer.appendNode(BuildKey::Message, message);
   if (isIndexedOp(classScope.info, message)) {
      writer.appendNode(BuildKey::IndexTableMode);
   }
   writer.closeNode();

   if (implicitMode) {
      // if it is an implicit mode (auto generated multi-method)
      if (classScope.extensionDispatcher) {
         writer.appendNode(BuildKey::Argument, 0);

         writer.newNode(BuildKey::RedirectOp, node.arg.reference);
         writer.closeNode();
      }
      else if (node.arg.reference) {
         // if it is a special case of the multimethod - conversion dispatcher
         // the argument should be typecasted
         if (getArgCount(message) == 1 && getAction(message) == getAction(scope.moduleScope->buildins.constructor_message)) {
            writer.appendNode(BuildKey::Argument);
         }

         writer.appendNode(BuildKey::RedirectOp, node.arg.reference);
      }
      else {
         SyntaxNode targetNode = node.findChild(SyntaxKey::Target);
         assert(targetNode != SyntaxKey::None);

         writer.newNode(BuildKey::StrongRedirectOp, message);
         writer.appendNode(BuildKey::Type, targetNode.arg.reference);
         writer.closeNode();
      }
   }
}

static inline mssg_t retrieveWeakMessage(ref_t messageRef, ModuleBase* module)
{
   ref_t dummyRef = 0;
   return encodeMessage(
      module->mapAction(module->resolveAction(getAction(messageRef), dummyRef), 0, false),
      getArgCount(messageRef),
      getFlags(messageRef));
}

ObjectInfo Compiler :: compileRedirect(BuildTreeWriter& writer, CodeScope& codeScope, SyntaxNode node, ref_t outputRef, bool withDebugInfo)
{
   MethodScope* methodScope = Scope::getScope<MethodScope>(codeScope, Scope::ScopeLevel::Method);
   Expression expression(this, codeScope, writer, withDebugInfo, nullptr);

   ObjectInfo target = expression.compile(node.firstChild(), 0, EAttr::Parameter);

   mssg_t messageRef = codeScope.getMessageID();

   ref_t targetRef = resolveStrongType(codeScope, target.typeInfo);
   CheckMethodResult dummy = {};
   bool byRefCallMode = false;
   bool found = expression.resolveAndValidate(target, targetRef, messageRef, dummy, false, false);
   if (!found) {
      if (test(methodScope->info.extra_hints, (ref_t)MethodExtraHint::ByRefHandler)) {
         // if it is byref handler, call the original message and pass the result to the last argument
         ClassScope* classScope = Scope::getScope<ClassScope>(codeScope, Scope::ScopeLevel::Class);
         messageRef = classScope->retrieveByRefHandlerInvoker(messageRef);
         assert(messageRef != 0);

         byRefCallMode = true;
      }
      // try to call a weak message
      messageRef = retrieveWeakMessage(messageRef, codeScope.module);
   }

   ArgumentsInfo arguments;

   if (!test(messageRef, FUNCTION_MESSAGE))
      arguments.add(target);

   ObjectInfo outParam = {};
   if (!byRefCallMode) {
      for (auto it = methodScope->parameters.start(); !it.eof(); ++it) {
         arguments.add(methodScope->mapParameter(it.key(), EAttr::None));
      }
   }
   else {
      int counter = getArgCount(messageRef) - 1;
      for (auto it = methodScope->parameters.start(); !it.eof(); ++it) {
         if (counter > 0) {
            arguments.add(methodScope->mapParameter(it.key(), EAttr::None));
            counter--;
         }
         else outParam = methodScope->mapParameter(it.key(), EAttr::None);
      }
   }

   MessageCallOp callOp(&expression, node, target, false, false);
   callOp.initOp(messageRef, EAttr::None, 0);
   callOp.setImplicitSignature(getSignature(codeScope.module, messageRef));

   MessageResolution resolution = { true, messageRef };
   MessagingLogic::setSignatureStacksafe(*codeScope.moduleScope, callOp.getImplicitSignatureRef(), resolution.stackSafeAttr);

   ObjectInfo retVal = callOp.compile(resolution, arguments, EAttr::None);

   if (byRefCallMode) {
      //ref_t outputRef = resolveStrongType(codeScope, retVal.typeInfo);

      expression.compileAssigning(node, outParam, retVal);
   }

   if (outputRef) {
      retVal = expression.convertObject(node, expression.saveToTempLocal(retVal), outputRef, true, false, false, false);
   }

   expression.scope.syncStack();

   return retVal;
}

ObjectInfo Compiler :: compileResendCode(BuildTreeWriter& writer, CodeScope& codeScope, ObjectInfo source, SyntaxNode node, bool withDebugInfo)
{
   ObjectInfo retVal = {};

   if (!node.arg.reference) {
      bool propertyMode = node.firstChild().key == SyntaxKey::PropertyOperation;

      SyntaxNode current = node.firstChild().firstChild();
      bool superMode = false;
      while (current == SyntaxKey::Attribute) {
         if (!_logic->validateResendAttribute(current.arg.reference, superMode)) {
            codeScope.raiseWarning(WARNING_LEVEL_1, wrnInvalidHint, current);
         }
         current = current.nextNode();
      }

      ObjectInfo target = source;
      if (superMode) {
         switch (source.kind) {
         case ObjectKind::SelfLocal:
            source.kind = ObjectKind::SuperLocal;
            target = source;
            break;
         case ObjectKind::ConstructorSelf:
         case ObjectKind::Class:
         case ObjectKind::ClassSelf:
         {
            // NOTE : for the constructor redirect - use the class parent as a target (still keeping the original class
            // as a parameter)
            ClassInfo classInfo;
            if (_logic->defineClassInfo(*codeScope.moduleScope, classInfo,
               source.kind == ObjectKind::ConstructorSelf ? source.extra : source.reference,
               true))
            {
               ObjectInfo temp = mapClassSymbol(codeScope, classInfo.header.parentRef);
               if (source.kind == ObjectKind::ConstructorSelf) {
                  target.typeInfo = temp.typeInfo;
                  target.extra = temp.reference;
               }
               else target = temp;
            }
            else codeScope.raiseError(errInvalidOperation, node);
            break;
         }
         default:
            codeScope.raiseError(errInvalidOperation, node);
            break;
         }
      }

      Expression expression(this, codeScope, writer, withDebugInfo, nullptr);

      if (!propertyMode && isWithSpreadOperation(current)) {
         expression.resolveSpeadOperationArgAtCompiletime(current, source);
         // HOTFIX: refresh key, it may be changed
         current.refresh();
      }         

      MessageCallOp callOp(&expression, node, target, false, false);
      ArgumentsInfo arguments;
      ArgumentsInfo updatedOuterArgs;

      callOp.initOp(mapMessage(codeScope, current, propertyMode, codeScope.isExtension(), false), EAttr::None);

      int resolvedNillableArgs = 0;
      mssg_t resolvedMessage = _logic->resolveSingleDispatch(*codeScope.moduleScope,
         retrieveType(codeScope, source), callOp.getOpMessageId(), isSelfCall(source), resolvedNillableArgs);

      ref_t expectedSignRef = 0;
      if (resolvedMessage)
         codeScope.module->resolveAction(getAction(resolvedMessage), expectedSignRef);

      if (!callOp.isFunctionMessage())
         arguments.add(source);

      ArgumentListType argListType = ArgumentListType::Normal;
      callOp.setImplicitSignature(expression.compileMessageArguments(current, arguments, expectedSignRef,
         EAttr::NoPrimitives, argListType, resolvedNillableArgs));

      EAttr opMode = EAttr::CheckShortCircle;
      if (argListType == ArgumentListType::VariadicArgList || argListType == ArgumentListType::VariadicArgListWithTypecasting) {
         callOp.markAsVariadic();

         mssg_t message = callOp.getOpMessageId();
         if (getArgCount(message) > 2)
            callOp.overrideOp(overwriteArgCount(message, 2));

         opMode = opMode |
            ((argListType == ArgumentListType::VariadicArgList) ? EAttr::WithVariadicArg : EAttr::WithVariadicArgCast);
      }
      else if (argListType == ArgumentListType::SpreadingArgList) {
         callOp.markAsWeak();
      }

      retVal = callOp.compile({ callOp.getOpMessageId() }, arguments, opMode);

      expression.scope.syncStack();
   }
   else assert(false);

   SyntaxNode current = node.nextNode();
   if (current == SyntaxKey::CodeBlock) {
      MethodScope* methodScope = Scope::getScope<MethodScope>(codeScope, Scope::ScopeLevel::Method);
      if (methodScope->constructorMode) {
         // HOTFIX : overwrite self variable for the redirect constructor code

         // stack should contains current self reference
         // the original message should be restored if it is a generic method
         writer.appendNode(BuildKey::Assigning, methodScope->selfLocal);
      }

      retVal = compileCode(writer, codeScope, current, methodScope->closureMode);
   }

   return retVal;
}

void Compiler::compileDispatchCode(BuildTreeWriter& writer, CodeScope& codeScope, SyntaxNode node)
{
   ClassScope* classScope = Scope::getScope<ClassScope>(codeScope, Scope::ScopeLevel::Class);

   compileMultidispatch(writer, codeScope, *classScope, node, true);
}

void Compiler::compileConstructorDispatchCode(BuildTreeWriter& writer, CodeScope& codeScope,
   ClassScope& classClassScope, SyntaxNode node)
{
   compileMultidispatch(writer, codeScope, classClassScope, node, true);
}

void Compiler::compileDirectResendCode(BuildTreeWriter& writer, /*CodeScope& codeScope, */SyntaxNode node)
{
   mssg_t dispatchMessage = node.arg.reference;

   SyntaxNode targetNode = node.findChild(SyntaxKey::Target);
   ref_t disptachTarget = targetNode.arg.reference;
   if (!disptachTarget)
      assert(false);

   writer.newNode(BuildKey::StrongRedirectOp, dispatchMessage);
   writer.appendNode(BuildKey::Type, disptachTarget);
   writer.closeNode();
}

void Compiler::compileDispatchProberCode(BuildTreeWriter& writer, CodeScope& scope, SyntaxNode node)
{
   ClassScope* classScope = Scope::getScope<ClassScope>(scope, Scope::ScopeLevel::Class);

   mssg_t message = scope.getMessageID();
   mssg_t dispatchMessage = node.arg.reference;
   MethodInfo dispatchInfo = classScope->info.methods.get(dispatchMessage);

   bool indexTableMode = false;
   BuildKey op = BuildKey::DispatchingOp;
   ref_t    opRef = classScope->info.attributes.get({ dispatchMessage, ClassAttribute::OverloadList });
   if (!opRef)
      scope.raiseError(errIllegalOperation, node);

   if (MethodInfo::checkVisibility(dispatchInfo, MethodHint::Internal)) {
      // NOTE : the check must preceed the next one to correctly deal with internal indexed messages
      indexTableMode = true;
   }
   else if (test(classScope->info.header.flags, elSealed) || CompilerLogic::isSealedMethod(dispatchMessage, dispatchInfo)) {
      op = BuildKey::SealedDispatchingOp;
   }

   writer.newNode(op, opRef);
   writer.appendNode(BuildKey::Message, dispatchMessage);
   if (indexTableMode)
      writer.appendNode(BuildKey::IndexTableMode);
   writer.closeNode();

   SyntaxNode targetNode = node.findChild(SyntaxKey::Target);
   if (targetNode != SyntaxKey::None) {
      writer.newNode(BuildKey::StrongRedirectOp, message);
      writer.appendNode(BuildKey::Type, targetNode.arg.reference);
      writer.closeNode();
   }
   else {
      writer.appendNode(BuildKey::AccSwapping, 1);

      // get feedback arg
      writer.appendNode(BuildKey::RedirectOp, overwriteArgCount(scope.moduleScope->buildins.invoke_message, 2));
   }
}

mssg_t Compiler :: declareInplaceConstructorHandler(mssg_t message, MethodInfo& methodInfo, ClassScope& classScope, ClassScope& classClassScope)
{
   ref_t actionRef, flags;
   pos_t argCount;
   decodeMessage(message, actionRef, argCount, flags);

   flags &= ~FUNCTION_MESSAGE;

   ref_t signRef = 0;
   ustr_t actionName = classScope.module->resolveAction(actionRef, signRef);
   ref_t signArgs[ARG_COUNT];
   size_t signLen = classScope.module->resolveSignature(signRef, signArgs);

   // insert a struct variable
   for (size_t i = signLen; i > 0; i--)
      signArgs[i] = signArgs[i - 1];

   signArgs[0] = classScope.reference;

   // HOTFIX : use weak reference as a message argument
   if (test(classScope.info.header.flags, elTemplatebased))
      signArgs[0] = mapAsWeakReference(classClassScope.moduleScope, signArgs[0]);

   signLen++;

   mssg_t inplaceMessage = encodeMessage(
      classScope.module->mapAction(
         actionName, classScope.module->mapSignature(signArgs, signLen, false), false), argCount + 1, flags | STATIC_MESSAGE);

   if (!classClassScope.info.methods.exist(inplaceMessage)) {
      if (MethodInfo::checkVisibility(methodInfo, MethodHint::Protected)) {
         mssg_t publicInplaceMessage = encodeMessage(
            classScope.module->mapAction(
               CONSTRUCTOR_MESSAGE, classScope.module->mapSignature(signArgs, signLen, false), false), argCount + 1, flags | STATIC_MESSAGE);

         classClassScope.addMssgAttribute(publicInplaceMessage,
            ClassAttribute::ProtectedAlias, inplaceMessage);
      }

      MethodInfo info = { };

      info.hints |= (ref_t)MethodHint::Private;
      info.hints |= (ref_t)MethodHint::Sealed;
      info.hints |= (ref_t)MethodHint::Stacksafe;

      classClassScope.info.methods.add(inplaceMessage, info);
      classClassScope.save();
   }

   return inplaceMessage;
}

mssg_t Compiler::compileInplaceConstructorHandler(BuildTreeWriter& writer, MethodScope& invokerScope, ClassScope& classClassScope,
   SyntaxNode current, SyntaxNode methodNode, mssg_t byRefMessage)
{
   ClassScope* classScope = Scope::getScope<ClassScope>(invokerScope, Scope::ScopeLevel::Class);

   MethodScope privateScope(classScope);
   // copy parameters
   for (auto it = invokerScope.parameters.start(); !it.eof(); ++it) {
      privateScope.parameters.add(it.key(), *it);
   }

   privateScope.info = classClassScope.info.methods.get(byRefMessage);

   privateScope.message = byRefMessage | STATIC_MESSAGE;
   privateScope.info.hints |= (ref_t)MethodHint::Private;
   privateScope.info.hints |= (ref_t)MethodHint::Sealed;
   privateScope.info.hints |= (ref_t)MethodHint::Stacksafe;

   privateScope.byRefReturnMode = true;
   privateScope.nestedMode = invokerScope.nestedMode;
   privateScope.functionMode = false;
   privateScope.isEmbeddable = _logic->isEmbeddableStruct(classScope->info.header.flags);
   privateScope.constructorMode = true;

   // NOTE self local is a first argument
   privateScope.selfLocal = -1;

   CodeScope codeScope(&privateScope);
   beginMethod(writer, privateScope, methodNode, BuildKey::Method, classScope->withDebugInfo);
   writer.appendNode(BuildKey::OpenFrame);

   if (methodNode.existChild(SyntaxKey::FillingAttr)) {
      Expression expression(this, codeScope, writer, false, nullptr);

      expression.writeObjectInfo(privateScope.mapSelf());
      fillObject(writer, classScope->info, invokerScope.moduleScope->ptrSize);
   }
   if (classScope->info.methods.exist(invokerScope.moduleScope->buildins.init_message)) {
      Expression expression(this, codeScope, writer, false, nullptr);

      expression.writeObjectInfo(privateScope.mapSelf());

      compileInlineInitializing(writer, *classScope, methodNode);
   }

   switch (current.key) {
      case SyntaxKey::CodeBlock:
         compileCode(writer, codeScope, current, false, !classScope->withDebugInfo);
         break;
      case SyntaxKey::None:
         break;
      default:
         assert(false);
         break;
   }

   codeScope.syncStack(&privateScope);
   writer.appendNode(BuildKey::CloseFrame);
   endMethod(writer, privateScope);

   return privateScope.message;
}

void Compiler :: declareByRefHandler(MethodScope& privateScope, MethodScope& invokerScope)
{
   // copy parameters
   for (auto it = invokerScope.parameters.start(); !it.eof(); ++it) {
      privateScope.parameters.add(it.key(), *it);
   }

   // add byref return arg
   TypeInfo refType = { V_OUTWRAPPER, invokerScope.info.outputRef };
   auto sizeInfo = _logic->defineStructSize(*invokerScope.moduleScope, resolvePrimitiveType(*invokerScope.moduleScope, refType, false));

   int offset = invokerScope.parameters.count() + 1u;
   privateScope.parameters.add(RETVAL_ARG, { offset, refType, sizeInfo.size });

   privateScope.byRefReturnMode = true;
   privateScope.nestedMode = invokerScope.nestedMode;
   privateScope.functionMode = invokerScope.functionMode;
   privateScope.isEmbeddable = invokerScope.isEmbeddable;
}

void Compiler :: compileByRefHandler(BuildTreeWriter& writer, MethodScope& invokerScope, SyntaxNode node, mssg_t byRefHandler)
{
   ClassScope* classScope = Scope::getScope<ClassScope>(invokerScope, Scope::ScopeLevel::Class);

   MethodScope privateScope(classScope);
   privateScope.message = byRefHandler;
   privateScope.info = classScope->info.methods.get(byRefHandler);
   declareByRefHandler(privateScope, invokerScope);   

   compileMethod(writer, privateScope, node, classScope->withDebugInfo);
}

void Compiler::compileByRefRedirectHandler(BuildTreeWriter& writer, MethodScope& invokerScope, SyntaxNode node,
   mssg_t byRefHandler)
{
   ClassScope* classScope = Scope::getScope<ClassScope>(invokerScope, Scope::ScopeLevel::Class);

   MethodScope redirectScope(classScope);
   // copy parameters
   for (auto it = invokerScope.parameters.start(); !it.eof(); ++it) {
      redirectScope.parameters.add(it.key(), *it);
   }

   // add byref return arg
   TypeInfo refType = { V_OUTWRAPPER, invokerScope.info.outputRef };
   auto sizeInfo = _logic->defineStructSize(*invokerScope.moduleScope, resolvePrimitiveType(*invokerScope.moduleScope, refType, false));

   int offset = invokerScope.parameters.count() + 1u;
   redirectScope.parameters.add(RETVAL_ARG, { offset, refType, sizeInfo.size });

   redirectScope.message = byRefHandler;

   // HOTFIX : mark it as stacksafe if required
   if (_logic->isEmbeddableStruct(classScope->info.header.flags))
      redirectScope.info.hints |= (ref_t)MethodHint::Stacksafe;

   redirectScope.nestedMode = invokerScope.nestedMode;
   redirectScope.functionMode = invokerScope.functionMode;
   redirectScope.isEmbeddable = invokerScope.isEmbeddable;

   classScope->info.methods.add(redirectScope.message, redirectScope.info);
   classScope->save();

   compileMethod(writer, redirectScope, node, classScope->withDebugInfo);
}

ObjectInfo Compiler::Expression :: compileByRefHandlerCall(ObjectInfo target, ref_t targetRef, mssg_t handler, MethodScope& methodScope)
{
   ArgumentsInfo arguments;

   ObjectInfo tempRetVal = declareTempLocal(targetRef, false);

   MessageCallOp callOp(this, {}, target, false, false);
   callOp.initOp(handler, EAttr::None, getSignature(scope.module, handler));
   MessageResolution resolution = { true, handler };
   if (methodScope.isExtension) {
      resolution.extensionRef = methodScope.getClassRef();
   }
   else if (!methodScope.functionMode)
      arguments.add(target);

   for (auto it = methodScope.parameters.start(); !it.eof(); ++it) {
      arguments.add(methodScope.mapParameter(it.key(), EAttr::None));
   }

   addOutRetVal(arguments, tempRetVal);

   MessagingLogic::setSignatureStacksafe(*scope.moduleScope, callOp.getImplicitSignatureRef(), resolution.stackSafeAttr);

   /*ObjectInfo retVal = */callOp.compile(resolution, arguments, EAttr::AllowPrivateCall);

   // return temp variable
   ObjectInfo retVal = boxArgument(tempRetVal, false, true, false);

   scope.syncStack();

   return retVal;
}

void Compiler :: compileByRefHandlerInvoker(BuildTreeWriter& writer, MethodScope& methodScope, CodeScope& codeScope, mssg_t handler, ref_t targetRef, bool withDebugInfo)
{
   writer.appendNode(BuildKey::OpenFrame);

   // stack should contains current self reference
   // the original message should be restored if it is a generic method
   methodScope.selfLocal = codeScope.newLocal();
   writer.appendNode(BuildKey::Assigning, methodScope.selfLocal);

   // calling the byref handler
   Expression expression(this, codeScope, writer, withDebugInfo, nullptr);
   ObjectInfo target = methodScope.mapSelf();
   ObjectInfo retVal = expression.compileByRefHandlerCall(target, targetRef, handler, methodScope);
   expression.writeObjectInfo(retVal);

   writer.appendNode(BuildKey::CloseFrame);
}

void Compiler :: compileAsyncInvoker(BuildTreeWriter& writer, MethodScope& methodScope, CodeScope& codeScope, mssg_t asyncFunction)
{
   writer.appendNode(BuildKey::OpenFrame);

   // stack should contains current self reference
   // the original message should be restored if it is a generic method
   methodScope.selfLocal = codeScope.newLocal();
   writer.appendNode(BuildKey::Assigning, methodScope.selfLocal);

   // calling the byref handler
   Expression expression(this, codeScope, writer, false, nullptr);
   ArgumentsInfo arguments;

   ObjectInfo target = methodScope.mapSelf();
   MessageCallOp callOp(&expression, {}, target, false, false);
   callOp.initOp(asyncFunction, EAttr::None);
   MessageResolution resolution = { true, asyncFunction };

   for (auto it = methodScope.parameters.start(); !it.eof(); ++it) {
      arguments.add(methodScope.mapParameter(it.key(), EAttr::None));
   }

   callOp.setImplicitSignature(getSignature(codeScope.module, asyncFunction));
   MessagingLogic::setSignatureStacksafe(*codeScope.moduleScope, callOp.getImplicitSignatureRef(), resolution.stackSafeAttr);

   ObjectInfo retVal = callOp.compile(resolution, arguments, EAttr::AllowPrivateCall);

   mssg_t resultMessage = encodeMessage(codeScope.module->mapAction(RESULT_MESSAGE, 0, false),
      1, PROPERTY_MESSAGE);
   
   arguments.clear();
   arguments.add(retVal);
   callOp = { &expression, {}, retVal, false, false };
   callOp.initOp(resultMessage, EAttr::None);
   callOp.compile(resultMessage, arguments, EAttr::None);

   expression.scope.syncStack();

   writer.appendNode(BuildKey::CloseFrame);
}

static inline bool isArg32(CompilerLogic* logic, ModuleScopeBase* moduleScope, ref_t typeRef)
{
   return logic->isCompatible(*moduleScope, { V_INT32 }, { typeRef }, CompatibleMode::None)
      || logic->isCompatible(*moduleScope, { V_PTR32 }, { typeRef }, CompatibleMode::None)
      || logic->isCompatible(*moduleScope, { V_UINT32 }, { typeRef }, CompatibleMode::None)
      || logic->isCompatible(*moduleScope, { V_FUNC_PTR32 }, { typeRef }, CompatibleMode::None)
      || logic->isCompatible(*moduleScope, { V_WINAPI_FUNC_PTR32 }, { typeRef }, CompatibleMode::None);
}

static inline bool isArg64(CompilerLogic* logic, ModuleScopeBase* moduleScope, ref_t typeRef)
{
   return logic->isCompatible(*moduleScope, { V_INT64 }, { typeRef }, CompatibleMode::None)
      || logic->isCompatible(*moduleScope, { V_PTR64 }, { typeRef }, CompatibleMode::None)
      || logic->isCompatible(*moduleScope, { V_FUNC_PTR64 }, { typeRef }, CompatibleMode::None);
}

void Compiler :: compileExternalCallback(BuildTreeWriter& writer, SymbolScope& scope, SyntaxNode node)
{
   MethodScope dummyScope(&scope);
   ref_t       signature[ARG_COUNT] = {};
   size_t      signatureLen = 0;

   pos_t       paramCount = 0;

   bool variadicMode = false;
   bool weakSignature = false;
   bool noSignature = false;
   declareParameters(dummyScope, node, true, false,
      variadicMode, weakSignature, noSignature, paramCount, signatureLen, signature);

   if (variadicMode || weakSignature)
      scope.raiseError(errInvalidOperation, node);

   writer.newNode(BuildKey::Procedure, scope.reference);

   NamespaceScope* ns = Scope::getScope<NamespaceScope>(scope, Scope::ScopeLevel::Namespace);
   writer.appendNode(BuildKey::Path, *ns->sourcePath);

   writer.newNode(BuildKey::Tape);

   writer.appendNode(BuildKey::OpenExtFrame);
   writer.appendNode(BuildKey::MarkAsCollectable);

   CodeScope codeScope(&scope);

   if (paramCount > 0) {
      // declare the output argument as a stack allocated variable and copy the values
      for (auto p_it = dummyScope.parameters.start(); !p_it.eof(); ++p_it) {
         Parameter param = *p_it;
         ObjectInfo variable = {};

         int size = 0;
         auto err = declareVariable(scope, p_it.key(), param.typeInfo, variable, size, nullptr, &codeScope, nullptr);
         assert(err == DeclarationError::None);

         writer.appendNode(BuildKey::LoadExtArg, -param.offset);

         if (isArg32(_logic, scope.moduleScope, param.typeInfo.typeRef)) {
            writer.appendNode(BuildKey::SavingIndex, variable.reference);
         }
         else if (isArg64(_logic, scope.moduleScope, param.typeInfo.typeRef)) {
            writer.appendNode(BuildKey::SavingLongIndex, variable.reference);
         }
      }
   }

   ObjectInfo retVal = { };

   SyntaxNode bodyNode = node.firstChild(SyntaxKey::ScopeMask);
   switch (bodyNode.key) {
      case SyntaxKey::CodeBlock:
         retVal = compileCode(writer, codeScope, bodyNode, true, !scope.withDebugInfo);
         break;
      default:
         scope.raiseError(errInvalidOperation, bodyNode);
         break;
   }

   codeScope.syncStack(&scope);

   // load the returning value as external retval
   if (!isArg64(_logic, scope.moduleScope, retVal.typeInfo.typeRef) 
      && !isArg32(_logic, scope.moduleScope, retVal.typeInfo.typeRef))
   {
      scope.raiseError(errInvalidOperation, node);
   }

   writer.appendNode(BuildKey::MarkAsNonCollectable);
   writer.appendNode(BuildKey::CloseExtFrame);

   writer.appendNode(BuildKey::ExtExit);

   writer.closeNode();
   saveFrameAttributes(writer, scope, scope.reserved1 + scope.reservedArgs, scope.reserved2);
   writer.closeNode();
}

void Compiler::writeMessageInfo(BuildTreeWriter& writer, MethodScope& scope)
{
   IdentifierString methodName;
   ByteCodeUtil::resolveMessageName(methodName, scope.module, scope.message);

   writer.appendNode(BuildKey::MethodName, *methodName);
}

void Compiler :: writeInlineFieldDebugInfo(BuildTreeWriter& writer, int fieldIndex, int selfIndex)
{
   writer.newNode(BuildKey::InlineField, fieldIndex + 1);
   writer.appendNode(BuildKey::StackIndex, selfIndex);
   writer.closeNode();
}

void Compiler :: writeParameterDebugInfo(BuildTreeWriter& writer, Scope& scope, int size, TypeInfo typeInfo,
   ustr_t name, int index)
{
   if (size > 0) {
      if (typeInfo.typeRef == scope.moduleScope->buildins.intReference) {
         writer.newNode(BuildKey::IntParameterAddress, name);
      }
      else if (typeInfo.typeRef == scope.moduleScope->buildins.longReference) {
         writer.newNode(BuildKey::LongParameterAddress, name);
      }
      else if (typeInfo.typeRef == scope.moduleScope->buildins.realReference) {
         writer.newNode(BuildKey::RealParameterAddress, name);
      }
      else {
         writer.newNode(BuildKey::ParameterAddress, name);

         ref_t classRef = typeInfo.typeRef;
         if (isPrimitiveRef(classRef))
            classRef = resolvePrimitiveType(*scope.moduleScope, typeInfo, true);

         ustr_t className = scope.moduleScope->module->resolveReference(classRef);
         if (isWeakReference(className)) {
            IdentifierString fullName(scope.module->name());
            fullName.append(className);

            writer.appendNode(BuildKey::ClassName, *fullName);
         }
         else writer.appendNode(BuildKey::ClassName, className);
      }
   }
   else if (size < 0) {
      switch (typeInfo.typeRef) {
         case V_INT16ARRAY:
            writer.newNode(BuildKey::ShortArrayParameter, name);
            break;
         case V_INT8ARRAY:
         case V_UINT8ARRAY:
            writer.newNode(BuildKey::ByteArrayParameter, name);
            break;
         case V_INT32ARRAY:
            writer.newNode(BuildKey::IntArrayParameter, name);
            break;
         case V_FLOAT64ARRAY:
            writer.newNode(BuildKey::RealArrayParameter, name);
            break;
         case V_FLOAT32ARRAY:
            writer.newNode(BuildKey::FloatArrayParameter, name);
            break;
         default:
            writer.newNode(BuildKey::Parameter, name); // !! temporal
            break;
      }      
   }
   else writer.newNode(BuildKey::Parameter, name);

   writer.appendNode(BuildKey::StackIndex, index);
   writer.closeNode();
}

void Compiler::writeMethodDebugInfo(BuildTreeWriter& writer, MethodScope& scope, bool withSelf, bool withInlineFields)
{
   if (withSelf) {
      ref_t classRef = scope.getClassRef();
      int classSize = _logic->defineStructSize(*scope.moduleScope, classRef).size;

      if (scope.constructorMode) {
         Parameter selfParam = { 1, { classRef }, classSize, false };

         writer.closeNode();

         writer.newNode(BuildKey::VariableInfo);
         addVariableInfo(writer.CurrentNode(), scope, "self", selfParam);
         writer.closeNode();

         writer.newNode(BuildKey::ArgumentsInfo);
      }
      else writeParameterDebugInfo(writer, scope, classSize,
         { classRef }, "self", -1);
   }

   int prefix = scope.functionMode ? 0 : -1;
   for (auto it = scope.parameters.start(); !it.eof(); ++it) {
      decltype(auto) paramInfo = *it;

      writeParameterDebugInfo(writer, scope, paramInfo.size, paramInfo.typeInfo,
         it.key(), prefix - paramInfo.offset);
   }

   if (withInlineFields) {
      InlineClassScope* nested = Scope::getScope<InlineClassScope>(scope, Scope::ScopeLevel::Class);

      for (auto it = nested->outers.start(); !it.eof(); ++it) {
         auto fieldInfo = nested->info.fields.get(it.key());

         writeInlineFieldDebugInfo(writer, fieldInfo.offset, 1);
      }
   }
}

void Compiler :: compileMethodInvoker(BuildTreeWriter& writer, MethodScope& scope, SyntaxNode node, bool withDebugInfo)
{
   CodeScope codeScope(&scope);

   if (scope.info.byRefHandler) {
      compileByRefHandler(writer, scope, node, scope.info.byRefHandler);

      beginMethod(writer, scope, node, BuildKey::Method, false);
      compileByRefHandlerInvoker(writer, scope, codeScope, scope.info.byRefHandler, scope.info.outputRef, withDebugInfo);
      codeScope.syncStack(&scope);
      endMethod(writer, scope);
   }
   else if (node.existChild(SyntaxKey::AsyncInvoker)) {
      mssg_t asyncFunction = node.findChild(SyntaxKey::AsyncInvoker).arg.reference;
      ref_t outputRef = scope.info.outputRef;

      mssg_t functionInvoker = scope.message;
      scope.message = asyncFunction;
      scope.info.outputRef = scope.moduleScope->buildins.taskReference;
      compileAsyncMethod(writer, scope, node, withDebugInfo);
      scope.message = functionInvoker;
      scope.info.outputRef = outputRef;

      beginMethod(writer, scope, node, BuildKey::Method, false);
      compileAsyncInvoker(writer, scope, codeScope, asyncFunction);
      codeScope.syncStack(&scope);
      endMethod(writer, scope);
   }
   else assert(false); // should never reach this point
}

ref_t Compiler :: saveInlineExpression(MethodScope& scope, SyntaxNode node)
{
   ref_t exprRef = scope.moduleScope->mapAnonymous("expr");

   SyntaxTree exprTree;
   SyntaxTreeWriter writer(exprTree);
   writer.newNode(SyntaxKey::Root);

   if (!scope.isExtension) {
      // add self if it is not an extension
      writer.appendNode(SyntaxKey::Parameter, *scope.moduleScope->selfVar);
   }
   for (auto it = scope.parameters.start(); !it.eof(); ++it) {
      writer.appendNode(SyntaxKey::Parameter, it.key());
   }

   writer.newNode(SyntaxKey::Expression);
   SyntaxTree::copyNode(writer, node);
   writer.closeNode();

   writer.closeNode();

   MemoryBase* target = scope.module->mapSection(exprRef | mskInlineInfo, false);
   exprTree.save(target);

   return exprRef;
}

void Compiler::compileMethod(BuildTreeWriter& writer, MethodScope& scope, SyntaxNode node, bool withDebugInfo)
{
   ClassScope* classScope = Scope::getScope<ClassScope>(scope, Scope::ScopeLevel::Class);

   SyntaxNode current = node.firstChild(SyntaxKey::MemberMask);

   if (test(scope.info.extra_hints, (ref_t)MethodExtraHint::HasInlineExpr)) {
      if (current.key != SyntaxKey::ReturnExpression)
         scope.raiseError(errIllegalMethod, node);

      ref_t exprRef = saveInlineExpression(scope, current);
      classScope->info.attributes.exclude({ scope.message, ClassAttribute::InlineExprRef });
      classScope->info.attributes.add({ scope.message, ClassAttribute::InlineExprRef }, exprRef);
   }

   CodeScope codeScope(&scope);

   beginMethod(writer, scope, node, BuildKey::Method, withDebugInfo);

   switch (current.key) {
      case SyntaxKey::CodeBlock:
      case SyntaxKey::ReturnExpression:
      case SyntaxKey::ResendDispatch:
      case SyntaxKey::Redirect:
         compileMethodCode(writer, classScope, scope, codeScope, node, false, withDebugInfo);
         break;
      case SyntaxKey::DirectResend:
         compileDirectResendCode(writer, /*codeScope, */current);
         break;
      case SyntaxKey::Importing:
         writer.appendNode(BuildKey::Import, current.arg.reference);
         break;
      case SyntaxKey::WithoutBody:
         scope.raiseError(errNoBodyMethod, node);
         break;
      case SyntaxKey::RedirectDispatch:
         compileDispatchCode(writer, codeScope, current);
         break;
      case SyntaxKey::RedirectTryDispatch:
         compileDispatchProberCode(writer, codeScope, current);
         break;
      default:
         break;
   }

   codeScope.syncStack(&scope);
   endMethod(writer, scope);

   if (_trackingUnassigned && current == SyntaxKey::CodeBlock)
      checkUnassignedVariables(scope, node);
}

void Compiler::checkUnassignedVariables(MethodScope& scope, SyntaxNode node)
{
   // warn if the variable was not assigned
   for (auto it = scope.parameters.start(); !it.eof(); ++it) {
      if ((*it).unassigned) {
         warnOnUnassignedParameter(node, scope, it.key());
      }
   }
}

ref_t Compiler :: resolveYieldType(Scope& scope, SyntaxNode node)
{
   SyntaxNode current = node.findChild(SyntaxKey::TemplateType);
   if (current != SyntaxKey::None) {
      auto typeInfo = resolveStrongTypeAttribute(scope, current.findChild(SyntaxKey::TemplateArg), TAttr::DeclarationMode);

      return typeInfo.typeRef;
   }

   return scope.moduleScope->buildins.superReference;
}

ref_t Compiler :: declareAsyncStatemachine(StatemachineClassScope& scope, SyntaxNode node)
{
   SyntaxNode current = node.findChild(SyntaxKey::TemplateType);
   if (current != SyntaxKey::None) {
      auto typeInfo = resolveStrongTypeAttribute(scope, current.findChild(SyntaxKey::TemplateArg), TAttr::DeclarationMode);

      scope.typeRef = resolveStateMachine(scope, scope.moduleScope->buildins.taskReference, typeInfo.typeRef);
      scope.resultRef = typeInfo.typeRef;

      return resolveStateMachine(scope, scope.moduleScope->buildins.asyncStatemachineReference, typeInfo.typeRef);
   }
   else {
      scope.typeRef = scope.moduleScope->buildins.taskReference;

      return scope.moduleScope->buildins.asyncStatemachineReference;
   }
}

void Compiler :: compileAsyncMethod(BuildTreeWriter& writer, MethodScope& scope, SyntaxNode node, bool withDebugInfo)
{
   // create a async method
   beginMethod(writer, scope, node, BuildKey::Method, withDebugInfo);

   // new stack frame
   writer.appendNode(BuildKey::OpenFrame);

   CodeScope codeScope(&scope);

   // stack should contains current self reference
   // the original message should be restored if it is a generic method
   scope.selfLocal = codeScope.newLocal();
   writer.appendNode(BuildKey::Assigning, scope.selfLocal);

   Expression expression(this, codeScope, writer, withDebugInfo, nullptr);

   // declare a state machine enumerator
   ref_t nestedRef = scope.moduleScope->mapAnonymous();
   StatemachineClassScope smScope(&expression.scope, nestedRef, true, withDebugInfo);
   ref_t baseRef = declareAsyncStatemachine(smScope, node);

   BuildNode buildNode = writer.CurrentNode();
   while (buildNode != BuildKey::Root)
      buildNode = buildNode.parentNode();

   BuildTreeWriter nestedWriter(buildNode);
   compileStatemachineClass(nestedWriter, smScope, node, baseRef, withDebugInfo);

   //   create a state machine enumerator
   int preservedContext = 0;
   expression.compileNestedInitializing(smScope, nestedRef, preservedContext);

   ObjectInfo retVal = { ObjectKind::Object, { nestedRef }, 0 };

   retVal = expression.saveToTempLocal(retVal);

   ObjectInfo contextField = smScope.mapContextField();
   contextField.kind = ObjectKind::LocalField;
   contextField.extra = contextField.reference;
   contextField.argument = retVal.argument;

   pos_t contextSize = smScope.contextSize;

   writer.appendNode(BuildKey::NilReference);
   writer.appendNode(BuildKey::SavingInStack);

   writer.newNode(BuildKey::CreatingStruct, contextSize);
   writer.appendNode(BuildKey::Type, scope.moduleScope->buildins.superReference);
   writer.closeNode();

   writer.appendNode(BuildKey::SetImmediateField, 0);

   expression.compileAssigning(node, contextField, { ObjectKind::Object }, true);

   //   invoke state machine enumerator "proceed" routine
   ArgumentsInfo args;
   args.add(mapClassSymbol(scope, baseRef));
   args.add(retVal);

   MessageCallOp callOp(&expression, node, args[0], false, false);
   callOp.initOp(encodeMessage(scope.module->mapAction(PROCEED_MESSAGE, 0, false), 2, 0), EAttr::None);

   int resolvedNillableArgs = 0;
   MessageResolution resolution = _logic->resolveSingleDispatch(*scope.moduleScope,
      retrieveType(scope, args[0]), callOp.getOpMessageId(), false, resolvedNillableArgs);
   if (resolution.message)
      resolution.resolved = true;

   retVal = callOp.compile(resolution, args, EAttr::None);

   //   return a result
   expression.compileConverting(node, retVal, scope.info.outputRef,
      scope.checkHint(MethodHint::Stacksafe));

   expression.scope.syncStack();
   codeScope.syncStack(&scope);

   writer.appendNode(BuildKey::CloseFrame);

   endMethod(writer, scope);
}

void Compiler :: compileYieldMethod(BuildTreeWriter& writer, MethodScope& scope, SyntaxNode node, bool withDebugInfo)
{
   beginMethod(writer, scope, node, BuildKey::Method, withDebugInfo);

   // new stack frame
   writer.appendNode(BuildKey::OpenFrame);

   CodeScope codeScope(&scope);

   // stack should contains current self reference
   // the original message should be restored if it is a generic method
   scope.selfLocal = codeScope.newLocal();
   writer.appendNode(BuildKey::Assigning, scope.selfLocal);

   Expression expression(this, codeScope, writer, withDebugInfo, nullptr);

   // create yield state machine
   ref_t nestedRef = scope.moduleScope->mapAnonymous();
   StatemachineClassScope smScope(&expression.scope, nestedRef, false, withDebugInfo);
   smScope.typeRef = resolveYieldType(scope, node);

   BuildNode buildNode = writer.CurrentNode();
   while (buildNode != BuildKey::Root)
      buildNode = buildNode.parentNode();

   BuildTreeWriter nestedWriter(buildNode);
   compileStatemachineClass(nestedWriter, smScope, node,
      resolveStateMachine(scope, scope.moduleScope->buildins.yielditTemplateReference, smScope.typeRef), withDebugInfo);

   ObjectInfo retVal = { ObjectKind::Object, { nestedRef }, 0 };

   int preservedContext = 0;
   expression.compileNestedInitializing(smScope, nestedRef, preservedContext);

   retVal = expression.saveToTempLocal(retVal);

   ObjectInfo contextField = smScope.mapContextField();
   contextField.kind = ObjectKind::LocalField;
   contextField.extra = contextField.reference;
   contextField.argument = retVal.argument;

   pos_t contextSize = smScope.contextSize;

   writer.appendNode(BuildKey::NilReference);
   writer.appendNode(BuildKey::SavingInStack);

   writer.newNode(BuildKey::CreatingStruct, contextSize);
   writer.appendNode(BuildKey::Type, scope.moduleScope->buildins.superReference);
   writer.closeNode();

   writer.appendNode(BuildKey::SetImmediateField, 0);

   expression.compileAssigning(node, contextField, { ObjectKind::Object }, true);

   expression.compileConverting(node, retVal, scope.info.outputRef,
      scope.checkHint(MethodHint::Stacksafe));

   codeScope.syncStack(&scope);

   writer.appendNode(BuildKey::CloseFrame);

   endMethod(writer, scope);
}

bool Compiler :: isCompatible(Scope& scope, ObjectInfo source, ObjectInfo target, bool resolvePrimitives, bool imgnoreNil)
{
   if (source.typeInfo.isPrimitive() && resolvePrimitives)
      source.typeInfo = { resolvePrimitiveType(*scope.moduleScope, source.typeInfo, false) };

   return _logic->isCompatible(*scope.moduleScope, target.typeInfo, source.typeInfo, imgnoreNil ? CompatibleMode::IgnoreNils : CompatibleMode::None);
}

bool Compiler::isDefaultOrConversionConstructor(Scope& scope, mssg_t message, bool internalOne, bool& isProtectedDefConst)
{
   ref_t actionRef = getAction(message);
   if (actionRef == getAction(scope.moduleScope->buildins.constructor_message)) {
      return true;
   }
   else if (actionRef == getAction(scope.moduleScope->buildins.protected_constructor_message)) {
      isProtectedDefConst = true;

      return true;
   }
   else if (getArgCount(message)) {
      ref_t dummy = 0;
      ustr_t actionName = scope.module->resolveAction(actionRef, dummy);
      if (actionName.compare(CONSTRUCTOR_MESSAGE2)) {
         isProtectedDefConst = true;
         return true;
      }
      else return actionName.endsWith(CONSTRUCTOR_MESSAGE);
   }
   else if (internalOne) {
      ref_t dummy = 0;
      ustr_t actionName = scope.module->resolveAction(actionRef, dummy);

      return actionName.endsWith(CONSTRUCTOR_MESSAGE);
   }
   else return false;
}

// NOTE : check if init_method is declared in the current class then call it
//        returns the parent class reference
void Compiler::callInitMethod(Expression& expression, SyntaxNode node, ClassInfo& info, ref_t reference)
{
   if (!info.methods.exist(expression.scope.moduleScope->buildins.init_message))
      return;

   if (info.header.parentRef != 0) {
      ClassInfo classInfo;
      _logic->defineClassInfo(*expression.scope.moduleScope, classInfo, info.header.parentRef);

      callInitMethod(expression, node, classInfo, info.header.parentRef);
   }

   MethodInfo initInfo = info.methods.get(expression.scope.moduleScope->buildins.init_message);
   if (!initInfo.inherited) {
      ArgumentsInfo args;
      args.add({ ObjectKind::Object, { reference }, 0 });

      MessageCallOp callOp(&expression, node, args[0], false, false);
      callOp.initOp(expression.scope.moduleScope->buildins.init_message, EAttr::None);
      MessageResolution resolution = { true, expression.scope.moduleScope->buildins.init_message };
      MessagingLogic::setSignatureStacksafe(*expression.scope.moduleScope, 0, resolution.stackSafeAttr);

      callOp.compile(resolution, args, EAttr::None);
   }
}

void Compiler::compileInlineInitializing(BuildTreeWriter& writer, ClassScope& classScope, SyntaxNode node)
{
   Expression expression(this, classScope, writer);

   callInitMethod(expression, node, classScope.info, classScope.reference);
}

void Compiler::compileDefConvConstructorCode(BuildTreeWriter& writer, MethodScope& scope,
   /*SyntaxNode node, */bool& newFrame)
{
   if (!newFrame) {
      // new stack frame
      writer.appendNode(BuildKey::OpenFrame);
      newFrame = true;
   }

   ClassScope* classScope = Scope::getScope<ClassScope>(scope, Scope::ScopeLevel::Class);

   if (test(classScope->info.header.flags, elDynamicRole))
      throw InternalError(errFatalError);

   createObject(writer, classScope->info, classScope->reference);
}

void Compiler :: compileInplaceDefConstructorCode(BuildTreeWriter& writer, SyntaxNode current, SyntaxNode methodNode,
   MethodScope& scope, CodeScope& codeScope, ClassScope& classClassScope/*, ref_t classFlags, bool newFrame*/)
{
   ClassScope* classScope = Scope::getScope<ClassScope>(scope, Scope::ScopeLevel::Class);

   mssg_t privateHandler = declareInplaceConstructorHandler(scope.message, scope.info, *classScope, classClassScope);

   // calling the byref handler
   scope.selfLocal = codeScope.newLocal();
   writer.appendNode(BuildKey::Assigning, scope.selfLocal);

   Expression expression(this, codeScope, writer, classScope->withDebugInfo, nullptr);
   ArgumentsInfo arguments;

   ObjectInfo target = mapClassSymbol(scope, classScope->reference);
   MessageResolution resolution = { true, privateHandler };

   arguments.add(scope.mapSelf());
   for (auto it = scope.parameters.start(); !it.eof(); ++it) {
      arguments.add(scope.mapParameter(it.key(), EAttr::None));
   }

   MessageCallOp callOp(&expression, {}, target, false, false);
   callOp.initOp(privateHandler, EAttr::None, getSignature(scope.module, privateHandler));

   MessagingLogic::setSignatureStacksafe(*scope.moduleScope, callOp.getImplicitSignatureRef(), resolution.stackSafeAttr);
   
   callOp.compile(resolution, arguments, EAttr::AllowPrivateCall);

   // return the created object
   expression.writeObjectInfo(scope.mapSelf(), current);

   expression.scope.syncStack();
   writer.appendNode(BuildKey::CloseFrame);

   codeScope.syncStack(&scope);
   endMethod(writer, scope);

   compileInplaceConstructorHandler(writer, scope, classClassScope,
      current, methodNode, privateHandler);
}

void Compiler::compileConstructorCode(BuildTreeWriter& writer, SyntaxNode node, SyntaxNode current, MethodScope& scope,
   CodeScope& codeScope, ClassScope& classClassScope, bool isDefConvConstructor, ref_t classFlags, bool newFrame)
{
   if (isDefConvConstructor) {
      // if it is a default / conversion (unnamed) constructor
      // call field initializers if available for default constructor
      ClassScope* classScope = Scope::getScope<ClassScope>(scope, Scope::ScopeLevel::Class);

      if (node.existChild(SyntaxKey::FillingAttr))
         fillObject(writer, classScope->info, scope.moduleScope->ptrSize);

      if (classScope->info.methods.exist(scope.moduleScope->buildins.init_message)) {
         compileInlineInitializing(writer, *classScope, node);
      }
   }

   switch (current.key) {
      case SyntaxKey::ResendDispatch:
         // implicit default constructor cannot have redirect statement - because it leads to calling itself
         if (scope.message == scope.moduleScope->buildins.constructor_message || scope.message == scope.moduleScope->buildins.protected_constructor_message)
            scope.raiseError(errInvalidOperation, node);
      case SyntaxKey::CodeBlock:
         compileMethodCode(writer, &classClassScope, scope, codeScope, node, newFrame, classClassScope.withDebugInfo);
         break;
      case SyntaxKey::ReturnExpression:
         compileRetExpression(writer, codeScope, current, EAttr::DynamicObject);
         writer.appendNode(BuildKey::CloseFrame);
         break;
      case SyntaxKey::DirectResend:
         compileDirectResendCode(writer, /*codeScope, */current);
         break;
      case SyntaxKey::Redirect:
         // redirect is not allowed for the constructor
         scope.raiseError(errInvalidOperation, node);
         break;
      case SyntaxKey::None:
         if (isDefConvConstructor && !test(classFlags, elDynamicRole)) {
            writer.appendNode(BuildKey::CloseFrame);
            break;
         }
      default:
         throw InternalError(errFatalError);
   }
}

void Compiler :: compileConstructor(BuildTreeWriter& writer, MethodScope& scope,
   ClassScope& classClassScope, SyntaxNode node, bool abstractMode)
{
   bool isProtectedDefConst = false;
   bool isDefConvConstructor = isDefaultOrConversionConstructor(scope, scope.message, MethodInfo::checkVisibility(scope.info, MethodHint::Internal), isProtectedDefConst);

   mssg_t defConstrMssg = scope.moduleScope->buildins.constructor_message;
   mssg_t protectedDefConstructor = classClassScope.getMssgAttribute(defConstrMssg, ClassAttribute::ProtectedAlias);
   if (protectedDefConstructor) {
      // if protected default constructor is declared - use it
      defConstrMssg = protectedDefConstructor;
      isProtectedDefConst = true;
   }
   else if (classClassScope.info.methods.exist(defConstrMssg | STATIC_MESSAGE)) {
      // if private default constructor is declared - use it
      defConstrMssg = defConstrMssg | STATIC_MESSAGE;
   }

   // NOTE : special case - abstract class with a protected constructor
   bool protectedAbstractMode = scope.isProtected() && abstractMode;

   beginMethod(writer, scope, node, BuildKey::Method, classClassScope.withDebugInfo);

   CodeScope codeScope(&scope);
   ref_t classFlags = codeScope.getClassFlags();

   SyntaxNode current = node.firstChild(SyntaxKey::MemberMask);
   bool retExpr = current == SyntaxKey::ReturnExpression;

   bool newFrame = false;
   if (current == SyntaxKey::ResendDispatch || current == SyntaxKey::RedirectDispatch || current == SyntaxKey::DirectResend) {
      // do not create a frame for resend operation
      // the object should not be created, because of redirecting
      isDefConvConstructor = false;
   }
   else if (isDefConvConstructor && (!test(classFlags, elDynamicRole) || scope.checkHint(MethodHint::Interpolator))) {
      // new stack frame
      writer.appendNode(BuildKey::OpenFrame);
      newFrame = true;

      if (retExpr) {
         // the object should not be created for returning expression
         isDefConvConstructor = false;
      }
   }
   else if (retExpr) {
      // new stack frame
      writer.appendNode(BuildKey::OpenFrame);
      newFrame = true;
   }
   else if (!test(classFlags, elDynamicRole)
      && (classClassScope.info.methods.exist(defConstrMssg) || protectedAbstractMode))
   {
      if (scope.checkHint(MethodHint::Multimethod)) {
         // NOTE : the dispatch statement must be before the default constructor call
         // to avoid the doublicate allocating
         compileMultidispatch(writer, codeScope, classClassScope, node, false);
      }

      // new stack frame
      writer.appendNode(BuildKey::OpenFrame);
      newFrame = true;

      if (!retExpr) {
         if (test(defConstrMssg, STATIC_MESSAGE)) {
            // NOTE : if the the constructor is private - it must be called directly (the class cannot be inherited in this case, so it is not polymorphic anymore)
            writer.newNode(BuildKey::DirectCallOp, defConstrMssg);
            writer.appendNode(BuildKey::Type, classClassScope.reference);
            writer.closeNode();
         }
         else {
            // NOTE : the named constructor should be polymorphic, depending on the message target
            writer.appendNode(BuildKey::Local, -1);
            writer.newNode(BuildKey::CallOp, defConstrMssg);
            writer.appendNode(BuildKey::VMTIndex, 1); // built-in constructor entry should be the second entry in VMT
            writer.closeNode();
         }
      }
   }
   // if it is a dynamic object implicit constructor call is not possible
   else scope.raiseError(errIllegalConstructor, node);

   if (current == SyntaxKey::RedirectDispatch) {
      compileConstructorDispatchCode(writer, codeScope, classClassScope, current);
   }
   else {
      bool inPlaceConstructor = false;
      if (isDefConvConstructor && !test(classFlags, elDynamicRole)) {
         // if it is a default / conversion (unnamed) constructor
         // it should create the object
         compileDefConvConstructorCode(writer, scope, /*node, */newFrame);

         if (getArgCount(scope.message) < 2 && test(classFlags, elStructureRole))
            inPlaceConstructor = true;
      }

      if (inPlaceConstructor) {
         compileInplaceDefConstructorCode(writer, current, node, scope, codeScope,
            classClassScope/*, classFlags, newFrame*/);

         // NOTE : the procedure closes the scope itself
         return;
      }
      else compileConstructorCode(writer, node, current, scope, codeScope,
         classClassScope, isDefConvConstructor, classFlags, newFrame);
   }

   codeScope.syncStack(&scope);

   endMethod(writer, scope);
}

void Compiler::initializeMethod(ClassScope& scope, MethodScope& methodScope, SyntaxNode current)
{
   methodScope.message = current.arg.reference;
   methodScope.info = scope.info.methods.get(methodScope.message);
   methodScope.functionMode = test(methodScope.message, FUNCTION_MESSAGE);
   methodScope.isEmbeddable = methodScope.checkHint(MethodHint::Stacksafe);
   methodScope.isExtension = methodScope.checkHint(MethodHint::Extension);
   methodScope.targetSelfMode = methodScope.checkHint(MethodHint::TargetSelf);
   methodScope.nestedMode = scope.getScope(Scope::ScopeLevel::OwnerClass) != &scope;

   declareVMTMessage(methodScope, current, false, false, false);

   if (methodScope.info.outputRef) {
      SyntaxNode typeNode = current.findChild(SyntaxKey::Type, SyntaxKey::ArrayType, SyntaxKey::TemplateType, SyntaxKey::NullableType);
      if (typeNode != SyntaxKey::None) {
         resolveStrongTypeAttribute(scope, typeNode, TAttr::None);

         //TypeAttributes typeAttributes = {};
         //resolveTypeAttribute(scope, typeNode, typeAttributes, false, false);
         //if (typeAttributes.isNonempty())
         //   scope.raiseError(errInvalidOperation, typeNode);
      }
      else validateType(scope, methodScope.info.outputRef, current, false);

      if (methodScope.checkHint(MethodHint::VirtualReturn)) {
         TypeInfo refType = { V_OUTWRAPPER, methodScope.info.outputRef, false, methodScope.checkHint(MethodHint::Nillable)};

         SizeInfo sizeInfo = {};
         // add byref return arg
         if (_logic->isEmbeddable(*scope.moduleScope, methodScope.info.outputRef)) {
            sizeInfo = _logic->defineStructSize(*scope.moduleScope,
               resolvePrimitiveType(*scope.moduleScope, refType, false));
         }
         else resolvePrimitiveType(*scope.moduleScope, refType, false);

         int offset = methodScope.parameters.count() + 1u;
         methodScope.parameters.add(RETVAL_ARG, { offset, refType, sizeInfo.size });

         methodScope.byRefReturnMode = true;
      }
   }
}

void Compiler :: compileProxyDispatcher(BuildTreeWriter& writer, CodeScope& codeScope, SyntaxNode node)
{
   SyntaxNode objNode = node.firstChild(SyntaxKey::DeclarationMask).firstChild();

   // NOTE : the redirect target must be a simple variable
   assert(objNode == SyntaxKey::Object);

   Expression expression(this, codeScope, writer, false, nullptr);

   ObjectInfo target = expression.compile(objNode, 0, EAttr::None);
   switch (target.kind) {
      // NOTE : the redirect operation must be done without creating a new frame
      case ObjectKind::OuterSelf:
      case ObjectKind::Outer:
         writer.appendNode(BuildKey::Argument);
         writer.appendNode(BuildKey::Field, target.reference);
         break;
      case ObjectKind::OuterField:
         writer.appendNode(BuildKey::Argument);
         writer.appendNode(BuildKey::Field, target.reference);
         writer.appendNode(BuildKey::Field, target.extra);
         break;
      default:
         codeScope.raiseError(errInvalidProxyRedirect, node);
         break;
   }

   writer.appendNode(BuildKey::RedirectOp);
}

void Compiler :: compileRedirectDispatcher(BuildTreeWriter& writer, MethodScope& scope, CodeScope& codeScope, SyntaxNode node,
   bool withGenerics, bool withDebugInfo)
{
   writer.appendNode(BuildKey::DispatchingOp);
   if (withGenerics) {
      writer.newNode(BuildKey::GenericDispatchingOp);
      writer.appendNode(BuildKey::Message,
         encodeMessage(scope.module->mapAction(GENERIC_PREFIX, 0, false), 0, 0));
      writer.closeNode();
   }

   // new stack frame
   writer.appendNode(BuildKey::OpenFrame);

   // stack should contains current self reference
   // the original message should be restored if it is a generic method
   scope.selfLocal = codeScope.newLocal();
   writer.appendNode(BuildKey::Assigning, scope.selfLocal);

   Expression expression(this, codeScope, writer, withDebugInfo, nullptr);

   ObjectInfo mssgVar = expression.declareTempStructure({ sizeof(mssg_t) });
   writer.appendNode(BuildKey::SavingIndex, mssgVar.reference);

   ObjectInfo retVal = { };

   SyntaxNode bodyNode = node.firstChild(SyntaxKey::ScopeMask);
   switch (bodyNode.key) {
      case SyntaxKey::Expression:
         retVal = expression.compile(bodyNode, 0, EAttr::None);
         break;
      default:
         scope.raiseError(errInvalidOperation, node);
         break;
   }

   retVal = expression.boxArgument(retVal, false, true, false);

   expression.writeObjectInfo(retVal);

   writer.appendNode(BuildKey::LoadingIndex, mssgVar.reference);

   expression.scope.syncStack();

   writer.appendNode(BuildKey::CloseFrame, -1);
   writer.appendNode(BuildKey::RedirectOp);
}

static inline bool hasVariadicFunctionDispatcher(Compiler::ClassScope* classScope, bool& mixedDispatcher)
{
   bool normalVariadic = false;
   bool functionVariadic = false;
   for (auto it = classScope->info.methods.start(); !it.eof(); ++it) {
      mssg_t m = it.key();

      if ((m & PREFIX_MESSAGE_MASK) == VARIADIC_MESSAGE) {
         if (test(m, FUNCTION_MESSAGE)) {
            functionVariadic = true;
         }
         else normalVariadic = true;
      }
   }

   if (functionVariadic) {
      if (normalVariadic)
         mixedDispatcher = true;

      return true;
   }
   else return false;
}

void Compiler :: compileDispatchAndCastMethod(BuildTreeWriter& writer, MethodScope& scope, SyntaxNode node)
{
   beginMethod(writer, scope, node, BuildKey::Method, false);

   assert(node != SyntaxKey::None);

   SyntaxNode current = node.firstChild(SyntaxKey::MemberMask);
   assert(current.key == SyntaxKey::RedirectCastDispatch);

   SyntaxNode outputNode = current.findChild(SyntaxKey::OutputInfo);
   assert(outputNode.arg.reference != 0);

   // new stack frame
   writer.appendNode(BuildKey::OpenFrame);

   CodeScope codeScope(&scope);
   Expression expression(this, codeScope, writer, false, nullptr);

   ObjectInfo mssgVar = expression.declareTempStructure({ sizeof(mssg_t) });
   writer.appendNode(BuildKey::SavingIndex, mssgVar.reference);

   ObjectInfo castMssgVar = expression.declareTempStructure({ sizeof(mssg_t) });
   ref_t signRef = scope.module->mapSignature(&outputNode.arg.reference, 1, false);
   ref_t actionRef = scope.module->mapAction(CAST_MESSAGE, signRef, false);
   writer.appendNode(BuildKey::SetMessage, encodeMessage(actionRef, 1, CONVERSION_MESSAGE));
   writer.appendNode(BuildKey::SavingIndex, castMssgVar.reference);

   writer.appendNode(BuildKey::ProcRedirect, current.arg.reference);

   expression.scope.syncStack();
   codeScope.syncStack(&scope);

   endMethod(writer, scope);
}

void Compiler::compileDispatcherMethod(BuildTreeWriter& writer, MethodScope& scope, SyntaxNode node,
   bool withGenerics, bool withOpenArgGenerics)
{
   ClassScope* classScope = Scope::getScope<ClassScope>(scope, Scope::ScopeLevel::Class);

   CodeScope codeScope(&scope);

   beginMethod(writer, scope, node, BuildKey::Method, false);

   if (node != SyntaxKey::None) {
      // if it is an explicit dispatcher
      SyntaxNode current = node.firstChild(SyntaxKey::MemberMask);
      switch (current.key) {
         case SyntaxKey::Importing:
            writer.appendNode(BuildKey::Import, current.arg.reference);
            break;
         case SyntaxKey::Redirect:
            if (node.existChild(SyntaxKey::ProxyDispatcher)) {
               compileProxyDispatcher(writer, codeScope, current);
            }
            else compileRedirectDispatcher(writer, scope, codeScope, current, withGenerics, false);
            break;
         default:
            scope.raiseError(errInvalidOperation, node);
            break;
      }
   }
   else {
      // if it is an implicit dispatcher
      if (withGenerics) {
         // !! temporally
         if (withOpenArgGenerics)
            scope.raiseError(errInvalidOperation, node);

         writer.appendNode(BuildKey::DispatchingOp);
         writer.newNode(BuildKey::GenericDispatchingOp);
         writer.appendNode(BuildKey::Message,
            encodeMessage(scope.module->mapAction(GENERIC_PREFIX, 0, false), 0, 0));
         writer.closeNode();

         writer.newNode(BuildKey::StrongRedirectOp, scope.moduleScope->buildins.dispatch_message);
         writer.appendNode(BuildKey::Type, classScope->info.header.parentRef);
         writer.closeNode();
      }
      // if it is open arg generic without redirect statement
      else if (withOpenArgGenerics) {
         Expression expression(this, codeScope, writer, false, nullptr);

         ref_t mask = VARIADIC_MESSAGE;
         bool mixedDispatcher = false;
         bool variadicFunction = hasVariadicFunctionDispatcher(classScope, mixedDispatcher);
         if (variadicFunction) {
            mask |= FUNCTION_MESSAGE;
         }

         // HOTFIX : an extension is a special case of a variadic function and a target should be included
         pos_t argCount = (!scope.isExtension && variadicFunction) ? 1 : 2;

         writer.appendNode(BuildKey::DispatchingOp);
         // open frame
         writer.appendNode(BuildKey::OpenFrame);
         // save the target
         ObjectInfo tempTarget = expression.saveToTempLocal({ ObjectKind::Object });
         // save incoming message
         scope.messageLocalAddress = allocateLocalAddress(codeScope, sizeof(mssg_t), false);
         writer.appendNode(BuildKey::SavingIndex, scope.messageLocalAddress);
         // unbox argument list
         writer.appendNode(BuildKey::LoadArgCount, 1);
         writer.appendNode(BuildKey::UnboxMessage, -1);

         // change incoming message to variadic multi-method
         writer.newNode(BuildKey::LoadingSubject,
            encodeMessage(getAction(scope.moduleScope->buildins.dispatch_message), argCount, mask));
         writer.appendNode(BuildKey::StackAddress, scope.messageLocalAddress);
         if (mixedDispatcher)
            writer.appendNode(BuildKey::Special, -1);
         writer.closeNode();

         // select the target
         expression.writeObjectInfo(tempTarget, node);

         // call the message
         writer.newNode(BuildKey::StrongResendOp, scope.moduleScope->buildins.dispatch_message);
         writer.appendNode(BuildKey::Type, classScope->info.header.parentRef);
         writer.closeNode();

         // close frame
         writer.appendNode(BuildKey::CloseFrame);

         expression.scope.syncStack();
      }
   }

   codeScope.syncStack(&scope);
   endMethod(writer, scope);
}

void Compiler::compileCustomDispatcher(BuildTreeWriter& writer, ClassScope& scope)
{
   MethodScope methodScope(&scope);
   methodScope.message = scope.moduleScope->buildins.dispatch_message;

   auto methodIt = scope.info.methods.getIt(methodScope.message);
   if (!methodIt.eof()) {
      methodScope.info = *methodIt;

      methodScope.info.inherited = false;

      *methodIt = methodScope.info;
   }
   else {
      methodScope.info.hints |= (ref_t)MethodHint::Dispatcher;
      scope.info.methods.add(methodScope.message, methodScope.info);
   }

   scope.info.header.flags |= elWithCustomDispatcher;

   compileDispatcherMethod(writer, methodScope, {},
      test(scope.info.header.flags, elWithGenerics),
      test(scope.info.header.flags, elWithVariadics));

   // overwrite the class info if required
   scope.save();
}

/*static inline void mapUninqueField(ClassInfo::FieldMap& fields, IdentifierString& name, FieldInfo info)
{
   size_t pos = name.length();
   int   index = 0;
   while (true) {
      name[pos] = 0;
      name.appendUInt(index++, 16);

      if (!fields.exist(*name)) {
         fields.add(*name, info);

         return;
      }
   }
}*/

void Compiler :: compileIteratorMethod(BuildTreeWriter& writer, MethodScope& scope, SyntaxNode node, bool withDebugInfo)
{
   StatemachineClassScope* classScope = Scope::getScope<StatemachineClassScope>(scope, Scope::ScopeLevel::Statemachine);

   assert(!scope.info.byRefHandler);

   beginMethod(writer, scope, node, BuildKey::Method, false);

   if (withDebugInfo)
      writer.appendNode(BuildKey::ArgumentsInfo);

   CodeScope codeScope(&scope);

   SyntaxNode current = node.firstChild(SyntaxKey::MemberMask);
   switch (current.key) {
      case SyntaxKey::CodeBlock:
      case SyntaxKey::ReturnExpression:
         compileMethodCode(writer, classScope, scope, codeScope, node, false, withDebugInfo);
         break;
      default:
         break;
   }

   codeScope.syncStack(&scope);

   if (withDebugInfo)
      injectSpecialArgumentInfo(writer, scope);

   endMethod(writer, scope);

   classScope->contextSize = scope.reserved2;

   if (_trackingUnassigned && current == SyntaxKey::CodeBlock)
      checkUnassignedVariables(scope, node);
}

void Compiler :: compileStatemachineClass(BuildTreeWriter& writer, StatemachineClassScope& scope, SyntaxNode node, ref_t parentRef, bool withDebugInfo)
{
   declareClassParent(parentRef, scope, node);
   generateClassFlags(scope, elNestedClass | elSealed);

   scope.info.attributes.exclude({ 0, ClassAttribute::RuntimeLoadable });

   writer.newNode(BuildKey::Class, scope.reference);

   NamespaceScope* ns = Scope::getScope<NamespaceScope>(scope, Scope::ScopeLevel::Namespace);
   if (withDebugInfo)
      writer.appendNode(BuildKey::Path, *ns->sourcePath);

   MethodScope methodScope(&scope);
   declareIteratorMessage(methodScope/*, node*/);

   compileIteratorMethod(writer, methodScope, node, withDebugInfo);

   // handle the abstract flag
   if (test(scope.info.header.flags, elAbstract)) {
      scope.abstractBasedMode = true;
      scope.info.header.flags &= ~elAbstract;
   }

   auto m_it = scope.info.methods.getIt(methodScope.message);
   if (!m_it.eof()) {
      (*m_it).inherited = true;
      (*m_it).hints &= ~(ref_t)MethodHint::Abstract;
      (*m_it).hints &= (ref_t)MethodHint::Yieldable;
   }
   else scope.info.methods.add(methodScope.message, methodScope.info);

   // set flags once again
   // NOTE : it should be called after the code compilation to take into consideration outer fields
   _logic->tweakClassFlags(*scope.moduleScope, scope.reference, scope.info, scope.isClassClass());

   writer.closeNode();

   scope.save();
}

void Compiler :: compileVMT(BuildTreeWriter& writer, ClassScope& scope, SyntaxNode node,
   bool exclusiveMode, bool ignoreAutoMultimethod)
{
   SyntaxNode current = node.firstChild();
   while (current != SyntaxKey::None) {
      switch (current.key) {
         case SyntaxKey::TemplateType:
         {
            TypeAttributes dummies = {};
            resolveTypeTemplate(scope, current, dummies, false);
            break;
         }
         case SyntaxKey::HasStaticConstructor:
            scope.withStaticConstructor = true;
            break;
         case SyntaxKey::NestedNamedClass:
            scope.addNestedNamedClass(current.identifier(), current.findChild(SyntaxKey::Target).arg.reference);
            break;
         case SyntaxKey::Class:
         {
            BuildNode bNode = writer.CurrentNode();
            while (bNode != BuildKey::Root)
               bNode = bNode.parentNode();

            BuildTreeWriter nestedWriter(bNode);
            NamespaceScope* ns = Scope::getScope<NamespaceScope>(scope, Scope::ScopeLevel::Namespace);

            Class classHelper(this, &scope, current.arg.reference, Visibility::Private, _withDebugInfo);
            classHelper.load();
            classHelper.compile(nestedWriter, *ns, current);

            break;
         }
         case SyntaxKey::Method:
         {
            if (exclusiveMode
               && (ignoreAutoMultimethod == SyntaxTree::ifChildExists(current, SyntaxKey::Autogenerated, -1)))
            {
               current = current.nextNode();
               continue;
            }

            Method method(this, scope);
            method.compile(writer, current);
            break;
         }
         case SyntaxKey::Constructor:
            if (_logic->isRole(scope.info.header.flags)) {
               scope.raiseError(errIllegalConstructor, node);
            }
            break;
         case SyntaxKey::StaticMethod:
            if (_logic->isRole(scope.info.header.flags)) {
               scope.raiseError(errIllegalStaticMethod, node);
            }
            break;
         case SyntaxKey::StaticInitializerMethod:
            compileStaticInitializerMethod(writer, scope, current);
            break;
         default:
            break;
      }

      current = current.nextNode();
   }

   // if the VMT conatains newly defined generic / variadic handlers, overrides default one
   if (testany(scope.info.header.flags, elWithGenerics | elWithVariadics)
      && scope.info.methods.get(scope.moduleScope->buildins.dispatch_message).inherited)
   {
      compileCustomDispatcher(writer, scope);
   }
}

void Compiler :: compileClassVMT(BuildTreeWriter& writer, ClassScope& classClassScope, ClassScope& scope, SyntaxNode node)
{
   SyntaxNode current = node.firstChild();
   // first pass - compile constructors
   while (current != SyntaxKey::None) {
      switch (current.key) {
         case SyntaxKey::Constructor:
         {
            Method method(this, scope);
            method.compileConstructor(writer, current, classClassScope);
            break;
         }
         default:
            break;
      }
      current = current.nextNode();
   }

   // second pass - compile static methods
   current = node.firstChild();
   while (current != SyntaxKey::None) {
      switch (current.key) {
         case SyntaxKey::StaticMethod:
         {
            Method method(this, classClassScope);

            method.compile(writer, current);
            break;
         }
         default:
            break;
      }
      current = current.nextNode();
   }

   // if the VMT conatains newly defined generic / variadic handlers, overrides default one
   if (testany(classClassScope.info.header.flags, elWithGenerics | elWithVariadics)
      && classClassScope.info.methods.get(scope.moduleScope->buildins.dispatch_message).inherited)
   {
      compileCustomDispatcher(writer, classClassScope);
   }
}

static inline bool isEmbeddableDispatcher(ModuleScopeBase* moduleScope, SyntaxNode current)
{
   SyntaxNode attr = current.firstChild();
   bool embeddable = false;
   bool implicit = true;
   while (attr != SyntaxKey::None) {
      if (attr == SyntaxKey::Attribute) {
         switch (attr.arg.reference) {
         case V_EMBEDDABLE:
            embeddable = true;
            break;
         case V_METHOD:
         case V_CONSTRUCTOR:
         case V_DISPATCHER:
            implicit = false;
            break;
         }
      }
      else if (attr == SyntaxKey::Name && embeddable && implicit) {
         if (moduleScope->attributes.get(attr.firstChild(SyntaxKey::TerminalMask).identifier()) == V_DISPATCHER) {
            return true;
         }
         else break;
      }

      attr = attr.nextNode();
   }

   return false;
}

void Compiler::injectInterfaceDispatch(Scope& scope, SyntaxNode node, ref_t parentRef)
{
   SyntaxNode current = node.firstChild();
   while (current != SyntaxKey::None) {
      if (current == SyntaxKey::Method && current.existChild(SyntaxKey::Redirect)) {
         if (isEmbeddableDispatcher(scope.moduleScope, current)) {
            SyntaxNode exprNode = current.findChild(SyntaxKey::Redirect).findChild(SyntaxKey::Expression);
            SyntaxNode objNode = exprNode.firstChild();
            if (objNode.nextNode() != SyntaxKey::None)
               scope.raiseError(errInvalidSyntax, node);
            SyntaxNode terminalNode = objNode.firstChild();

            VirtualMethods virtualMethods;
            _logic->generateVirtualDispatchMethod(*scope.moduleScope, parentRef, virtualMethods);

            for (pos_t i = 0; i < virtualMethods.count_pos(); i++) {
               decltype(auto) methInfo = virtualMethods.get(i);

               injectVirtualDispatchMethod(scope, node, methInfo.message, methInfo.outputType, methInfo.nillableArgs, terminalNode);
            }

            // interface class should no have a custom dispatcher
            current.setKey(SyntaxKey::Idle);

            return;
         }
      }

      current = current.nextNode();
   }
}

bool Compiler::isProxy(Scope& scope, SyntaxNode node)
{
   SyntaxNode current = node.firstChild();
   while (current != SyntaxKey::None) {
      switch (current.key) {
      case SyntaxKey::Method:
         if (current.arg.reference == scope.moduleScope->buildins.dispatch_message) {
            SyntaxNode exprNode = current.findChild(SyntaxKey::Redirect).firstChild();
            if (exprNode.firstChild() != SyntaxKey::Object || exprNode.firstChild().nextNode() != SyntaxKey::None) {
               return false;
            }
            else current.appendChild(SyntaxKey::ProxyDispatcher);
         }
         else return false;
         break;
      default:
         return false;
      }

      current = current.nextNode();
   }

   return true;
}

void Compiler :: compileNestedClass(BuildTreeWriter& writer, ClassScope& scope, SyntaxNode node, ref_t parentRef)
{
   NamespaceScope* ns = Scope::getScope<NamespaceScope>(scope, Scope::ScopeLevel::Namespace);
   scope.info.header.flags |= elNestedClass;

   bool virtualClass = true;
   // NOTE : check if it is in-place initialization
   SyntaxNode current = node.firstChild();
   while (current != SyntaxKey::None) {
      switch (current.key) {
         case SyntaxKey::Field:
         case SyntaxKey::Method:
            virtualClass = false;
            break;
         default:
            break;
      }

      current = current.nextNode();
   }

   if (virtualClass)
      scope.info.header.flags |= elVirtualVMT;

   declareClassParent(parentRef, scope, node);

   scope.info.attributes.exclude({ 0, ClassAttribute::RuntimeLoadable });

   ref_t dummy = 0;
   bool externalOp = false;
   declareClassAttributes(scope, {}, dummy, externalOp);
   if (externalOp)
      scope.raiseError(errInvalidOperation, node);

   if (scope.abstractBasedMode && test(scope.info.header.flags, elClosed | elNoCustomDispatcher))
   {
      // COMPILER MAGIC : inject interface implementation if dispatch method available
      injectInterfaceDispatch(scope, node, scope.info.header.parentRef);
   }

   bool withConstructors = false;
   bool withDefaultConstructor = false;
   declareVMT(scope, node, withConstructors, withDefaultConstructor, true, true, false);
   if (withConstructors)
      scope.raiseError(errIllegalConstructor, node);

   generateClassDeclaration(scope, node, elNestedClass | elSealed);

   // check if the nested class is a proxy class, and inject the required attribute
   bool proxy = scope.info.header.parentRef == scope.moduleScope->buildins.superReference && isProxy(scope, node);

   scope.save();

   // validate field types
   if (scope.info.fields.count() > 0 || scope.info.statics.count() > 0) {
      validateClassFields(scope, node);
   }

   BuildNode buildNode = writer.CurrentNode();
   while (buildNode != BuildKey::Root)
      buildNode = buildNode.parentNode();

   BuildTreeWriter nestedWriter(buildNode);

   nestedWriter.newNode(BuildKey::Class, scope.reference);

   nestedWriter.appendNode(BuildKey::Path, *ns->sourcePath);

   compileVMT(nestedWriter, scope, node, true, true);

   // set flags once again
   // NOTE : it should be called after the code compilation to take into consideration outer fields
   _logic->tweakClassFlags(*scope.moduleScope, scope.reference, scope.info, scope.isClassClass());

   // validate the proxy class and set the flag
   if (proxy && !_logic->validateDispatcherType(scope.info)) {
      scope.raiseError(errInvalidOperation, node);
   }

   // NOTE : compile once again only auto generated methods
   compileVMT(nestedWriter, scope, node, true, false);

   nestedWriter.closeNode();

   scope.save();
}

void Compiler::validateClassFields(ClassScope& scope, SyntaxNode node)
{
   SyntaxNode current = node.firstChild();
   while (current != SyntaxKey::None) {
      if (current == SyntaxKey::Field) {
         FieldAttributes attrs = {};
         readFieldAttributes(scope, current, attrs, false);

         if (attrs.isConstant) {
            ustr_t name = current.findChild(SyntaxKey::Name).firstChild(SyntaxKey::TerminalMask).identifier();

            auto fieldInfo = scope.info.statics.get(name);
            if (fieldInfo.valueRef == INVALID_REF)
               scope.raiseError(errNoInitializer, current.findChild(SyntaxKey::Name));
         }
      }

      current = current.nextNode();
   }
}

void Compiler::compileClass(BuildTreeWriter& writer, ClassScope& scope, SyntaxNode node)
{
#ifdef FULL_OUTOUT_INFO
   // info
   ustr_t name = scope.module->resolveReference(scope.reference);
   _errorProcessor->info(infoCurrentClass, name);
#endif // FULL_OUTOUT_INFO

   NamespaceScope* ns = Scope::getScope<NamespaceScope>(scope, Scope::ScopeLevel::Namespace);

   // validate field types
   if (scope.info.fields.count() > 0 || scope.info.statics.count() > 0) {
      validateClassFields(scope, node);
   }

   writer.newNode(BuildKey::Class, scope.reference);
   writer.appendNode(BuildKey::Path, *ns->sourcePath);

   compileVMT(writer, scope, node);

   writer.closeNode();

   scope.save();

   // compile explicit symbol
   compileClassSymbol(writer, scope);
}

void Compiler::compileClassClass(BuildTreeWriter& writer, ClassScope& classClassScope, ClassScope& scope,
   SyntaxNode node)
{
#ifdef FULL_OUTOUT_INFO
   // info
   ustr_t name = scope.module->resolveReference(scope.reference);
   _errorProcessor->info(infoCurrentClass, name);
#endif // FULL_OUTOUT_INFO

   NamespaceScope* ns = Scope::getScope<NamespaceScope>(classClassScope, Scope::ScopeLevel::Namespace);

   writer.newNode(BuildKey::Class, classClassScope.reference);
   writer.appendNode(BuildKey::Path, *ns->sourcePath);

   compileClassVMT(writer, classClassScope, scope, node);

   writer.closeNode();
}

void Compiler::compileNamespace(BuildTreeWriter& writer, NamespaceScope& ns, SyntaxNode node)
{
   SyntaxNode current = node.firstChild();
   while (current != SyntaxKey::None) {
      switch (current.key) {
         case SyntaxKey::SourcePath:
            ns.sourcePath.copy(current.identifier());
            break;
         case SyntaxKey::Namespace:
         {
            Namespace subNs(this, &ns);
            subNs.declareNamespace(current, false, false);
            copyParentNamespaceExtensions(ns, subNs.scope);

            compileNamespace(writer, subNs.scope, current);
            break;
         }
         case SyntaxKey::Symbol:
         {
            SymbolScope symbolScope(&ns, current.arg.reference, ns.defaultVisibility, _withDebugInfo);
            if (SyntaxTree::ifChildExists(current, SyntaxKey::Attribute, V_STATIC)) {
               symbolScope.type = SymbolKind::Static;
            }
            else if (SyntaxTree::ifChildExists(current, SyntaxKey::Attribute, V_THREADVAR)) {
               symbolScope.type = SymbolKind::ThreadVar;
            }

            symbolScope.visibility = ns.moduleScope->retrieveVisibility(symbolScope.reference);

            compileSymbol(writer, symbolScope, current);
            break;
         }
         case SyntaxKey::Class:
         {
            Class classHelper(this, &ns, current.arg.reference, ns.defaultVisibility, _withDebugInfo);
            classHelper.load();
            classHelper.compile(writer, ns, current);

            break;
         }
         case SyntaxKey::ExternalFunction:
         {
            SymbolScope procedureScope(&ns, current.arg.reference, ns.defaultVisibility, _withDebugInfo);
            compileExternalCallback(writer, procedureScope, current.findChild(SyntaxKey::Method));

            break;
         }            
         default:
            // to make compiler happy
            break;
      }

      current = current.nextNode();
   }
}

static inline void addPackageItem(SyntaxTreeWriter& writer, /*ModuleBase* module, */ustr_t str)
{
   writer.newNode(SyntaxKey::Expression);
   writer.newNode(SyntaxKey::Object);
   if (emptystr(str)) {
      writer.appendNode(SyntaxKey::string, "");
   }
   else writer.appendNode(SyntaxKey::string, str);
   writer.closeNode();
   writer.closeNode();
}

void Compiler::createPackageInfo(ModuleScopeBase* moduleScope, ManifestInfo& manifestInfo)
{
   ReferenceName sectionName("", PACKAGE_SECTION);
   ref_t packageRef = moduleScope->module->mapReference(*sectionName);

   SyntaxTree tempTree;
   SyntaxTreeWriter tempWriter(tempTree);

   tempWriter.newNode(SyntaxKey::PrimitiveCollection, packageRef);

   // namespace
   addPackageItem(tempWriter, /*moduleScope->module, */moduleScope->module->name());

   // package name
   addPackageItem(tempWriter, /*moduleScope->module, */manifestInfo.maninfestName);

   // package version
   addPackageItem(tempWriter, /*moduleScope->module, */manifestInfo.maninfestVersion);

   // package author
   addPackageItem(tempWriter, /*moduleScope->module, */manifestInfo.maninfestAuthor);

   tempWriter.closeNode();

   Interpreter interpreter(moduleScope, _logic);
   MetaScope scope(nullptr, Scope::ScopeLevel::Namespace);
   scope.module = moduleScope->module;
   scope.moduleScope = moduleScope;
   evalCollection(interpreter, scope, tempTree.readRoot(), {}, true, false);
}

void Compiler :: prepare(ModuleScopeBase* moduleScope, ForwardResolverBase* forwardResolver,
   ManifestInfo& manifestInfo)
{
   _trackingUnassigned = (_errorProcessor->getWarningLevel() == WarningLevel::Level3);

   Preparator helper(this, moduleScope, forwardResolver);
   helper.mapBuildinReferences();
   helper.mapBuildinMessages();
   helper.mapBuildinVariable();

   createPackageInfo(moduleScope, manifestInfo);

   if (!moduleScope->tapeOptMode)
      moduleScope->tapeOptMode = _tapeOptMode;

   if (!moduleScope->btapeOptMode)
      moduleScope->btapeOptMode = _optMode;
}

void Compiler::validateScope(ModuleScopeBase* moduleScope)
{
   if (moduleScope->buildins.superReference == 0)
      _errorProcessor->raiseInternalError(errNotDefinedBaseClass);
}

void Compiler::validateSuperClass(ClassScope& scope, SyntaxNode node) const
{
   if (!_noValidation && !scope.info.methods.exist(scope.moduleScope->buildins.dispatch_message))
      scope.raiseError(errNoDispatcher, node);
}

void Compiler::declareModuleIdentifiers(ModuleScopeBase* moduleScope, SyntaxNode node, ExtensionMap* outerExtensionList)
{
   SyntaxNode current = node.firstChild();
   while (current != SyntaxKey::None) {
      if (current == SyntaxKey::Namespace) {
         Namespace ns(this, moduleScope, _errorProcessor, _logic, outerExtensionList);
         ns.declare(current, false);
      }

      current = current.nextNode();
   }
}

bool Compiler::declareModule(ModuleScopeBase* moduleScope, SyntaxNode node, ExtensionMap* outerExtensionList, bool& repeatMode, bool forced)
{
   bool declared = false;

   SyntaxNode current = node.firstChild();
   while (current != SyntaxKey::None) {
      if (current == SyntaxKey::Namespace) {
         Namespace ns(this, moduleScope, _errorProcessor, _logic, outerExtensionList);

         // declare namespace
         ns.declareNamespace(current, false, true);

         // declare all module members - map symbol identifiers
         declared |= ns.declareMembers(current, repeatMode, forced);
      }

      current = current.nextNode();
   }

   return declared;
}

bool Compiler::declare(ModuleScopeBase* moduleScope, SyntaxTree& input, ExtensionMap* outerExtensionList)
{
   bool nothingToCompile = true;

   if (moduleScope->withValidation())
      validateScope(moduleScope);

   SyntaxNode root = input.readRoot();
   // declare all member identifiers
   declareModuleIdentifiers(moduleScope, root, outerExtensionList);

   // declare all members
   bool repeatMode = true;
   bool idle = false;
   while (repeatMode) {
      repeatMode = false;

      idle = !declareModule(moduleScope, root, outerExtensionList, repeatMode, false);
      if (idle && repeatMode) {
         repeatMode = false;
         // if the last declaration was not successful, force it last time
         idle = !declareModule(moduleScope, root, outerExtensionList, repeatMode, true);
      }

      nothingToCompile &= idle;
   }

   return nothingToCompile;
}

void Compiler::compile(ModuleScopeBase* moduleScope, SyntaxTree& input, BuildTree& output, ExtensionMap* outerExtensionList)
{
   BuildTreeWriter writer(output);
   writer.newNode(BuildKey::Root);

   SyntaxNode node = input.readRoot();
   SyntaxNode current = node.firstChild();
   while (current != SyntaxKey::None) {
      if (current == SyntaxKey::Namespace) {
         Namespace ns(this, moduleScope, _errorProcessor, _logic, outerExtensionList);
         ns.declareNamespace(current);

         compileNamespace(writer, ns.scope, current);

         _presenter->showProgress();
      }

      current = current.nextNode();
   }

   writer.closeNode();
}

static inline SyntaxNode newVirtualMultimethod(SyntaxNode classNode, SyntaxKey methodType, mssg_t message, Visibility visibility, bool isExtension, bool isSealed)
{
   ref_t hints = (ref_t)MethodHint::Multimethod | ((methodType == SyntaxKey::StaticMethod || isSealed) ? (ref_t)MethodHint::Sealed : (ref_t)MethodHint::Normal);

   switch (visibility) {
   case Visibility::Protected:
      hints |= (ref_t)MethodHint::Protected;
      break;
   case Visibility::Internal:
      hints |= (ref_t)MethodHint::Internal;
      break;
   case Visibility::Private:
      hints |= (ref_t)MethodHint::Private;
      break;
   default:
      break;
   }

   if (isExtension)
      hints |= (ref_t)MethodHint::Extension;

   SyntaxNode methodNode = classNode.appendChild(methodType, message);
   methodNode.appendChild(SyntaxKey::Hints, hints);

   return methodNode;
}

static inline SyntaxNode newVirtualMethod(SyntaxNode classNode, SyntaxKey methodType, mssg_t message, Visibility visibility, bool abstractOne)
{
   ref_t hints = methodType == SyntaxKey::StaticMethod ? (ref_t)MethodHint::Sealed : (ref_t)MethodHint::Normal;
   if (abstractOne)
      hints |= (ref_t)MethodHint::Abstract;

   switch (visibility) {
   case Visibility::Protected:
      hints |= (ref_t)MethodHint::Protected;
      break;
   case Visibility::Internal:
      hints |= (ref_t)MethodHint::Internal;
      break;
   default:
      break;
   }

   SyntaxNode methodNode = classNode.appendChild(methodType, message);
   methodNode.appendChild(SyntaxKey::Hints, hints);

   return methodNode;
}

static inline bool isSingleDispatch(SyntaxNode node, SyntaxKey methodType, mssg_t message, mssg_t& targetMessage)
{
   // !! currently constructor is not supporting single dispatch operation
   if (methodType == SyntaxKey::Constructor && test(message, FUNCTION_MESSAGE))
      return false;

   mssg_t foundMessage = 0;

   SyntaxNode current = node.firstChild();
   while (current != SyntaxKey::None) {
      if (current == methodType) {
         mssg_t multiMethod = current.findChild(SyntaxKey::Multimethod).arg.reference;
         if (multiMethod == message) {
            if (foundMessage) {
               return false;
            }
            else foundMessage = current.arg.reference;
         }
      }

      current = current.nextNode();
   }

   if (foundMessage) {
      targetMessage = foundMessage;

      return true;
   }
   else return false;
}

bool Compiler :: injectVirtualStrongTypedMultimethod(SyntaxNode classNode, SyntaxKey methodType, Scope& scope,
   mssg_t message, mssg_t resendMessage, TypeInfo outputInfo, Visibility visibility, bool isExtension, int nillableArgs, bool isSealed)
{
   bool variadicOne = (getFlags(resendMessage) & PREFIX_MESSAGE_MASK) == VARIADIC_MESSAGE;

   ref_t actionRef = getAction(resendMessage);
   ref_t signRef = 0;
   ustr_t actionName = scope.module->resolveAction(actionRef, signRef);

   ref_t signArgs[ARG_COUNT];
   size_t signLen = scope.module->resolveSignature(signRef, signArgs);
   // HOTFIX : make sure it has at least one strong-typed argument
   bool strongOne = false;
   for (size_t i = 0; i < signLen; i++) {
      if (signArgs[i] != scope.moduleScope->buildins.superReference) {
         strongOne = true;
         break;
      }
   }

   // HOTFIX : the weak argument list should not be type-casted
   // to avoid dispatching to the same method
   if (!strongOne)
      return false;

   SyntaxNode methodNode = newVirtualMultimethod(classNode, methodType, message, visibility, isExtension, isSealed);
   methodNode.appendChild(SyntaxKey::Autogenerated, -1); // -1 indicates autogenerated multi-method

   if (outputInfo.typeRef)
      addTypeInfo(scope, methodNode, SyntaxKey::OutputInfo, outputInfo);

   SyntaxNode resendExpr = methodNode.appendChild(SyntaxKey::ResendDispatch);
   SyntaxNode operationNode = resendExpr.appendChild(((resendMessage & PREFIX_MESSAGE_MASK) == PROPERTY_MESSAGE) ? SyntaxKey::PropertyOperation : SyntaxKey::MessageOperation);

   if (!actionName.compare(INVOKE_MESSAGE))
      operationNode.appendChild(SyntaxKey::Message).appendChild(SyntaxKey::identifier, actionName);

   size_t len = signLen - (variadicOne ? 1 : 0);

   String<char, 10> arg;
   for (size_t i = 0; i < len; i++) {
      bool isNillable = test(nillableArgs, 1 << i);

      arg.copy("$");
      arg.appendInt((int)i);

      SyntaxNode param = methodNode.appendChild(SyntaxKey::Parameter);
      SyntaxNode nameParam = param.appendChild(SyntaxKey::Name);
      nameParam.appendChild(SyntaxKey::identifier, arg.str());

      if (signArgs[i] != scope.moduleScope->buildins.superReference) {
         SyntaxNode castNode = operationNode.appendChild(SyntaxKey::Expression).appendChild(SyntaxKey::MessageOperation);
         SyntaxNode castObject = castNode.appendChild(SyntaxKey::Object);
         castObject.appendChild(SyntaxKey::Attribute, V_CONVERSION);
         castObject.appendChild(SyntaxKey::Type, signArgs[i]);
         castNode.appendChild(SyntaxKey::Message);
         if (isNillable) {
            SyntaxNode isNilOp = castNode.appendChild(SyntaxKey::Expression).appendChild(SyntaxKey::IsNilOperation);
            isNilOp.appendChild(SyntaxKey::Object).appendChild(SyntaxKey::identifier, arg.str());
            SyntaxNode nilObject = isNilOp.appendChild(SyntaxKey::Expression).appendChild(SyntaxKey::Object);
            nilObject.appendChild(SyntaxKey::Attribute, V_FORWARD);
            nilObject.appendChild(SyntaxKey::identifier, NILVALUE_FORWARD);
         }
         else castNode.appendChild(SyntaxKey::Expression).appendChild(SyntaxKey::Object).appendChild(SyntaxKey::identifier, arg.str());
      }
      else operationNode.appendChild(SyntaxKey::Expression).appendChild(SyntaxKey::Object).appendChild(SyntaxKey::identifier, arg.str());
   }

   if (variadicOne) {
      // pass variadic argument
      SyntaxNode param = methodNode.appendChild(SyntaxKey::Parameter);
      param.appendChild(SyntaxKey::Attribute, V_VARIADIC);
      param.appendChild(SyntaxKey::ArrayType).appendChild(SyntaxKey::Type, scope.moduleScope->buildins.superReference);
      SyntaxNode nameParam = param.appendChild(SyntaxKey::Name);
      nameParam.appendChild(SyntaxKey::identifier, "$x");

      // pass variadic argument
      if (signArgs[len] != scope.moduleScope->buildins.superReference) {
         SyntaxNode castNode = operationNode.appendChild(SyntaxKey::Expression).appendChild(SyntaxKey::MessageOperation);
         SyntaxNode castObject = castNode.appendChild(SyntaxKey::Object);
         castObject.appendChild(SyntaxKey::Attribute, V_CONVERSION);
         castObject.appendChild(SyntaxKey::Type, signArgs[len]);
         castNode.appendChild(SyntaxKey::Message);
         SyntaxNode varParamNode = castNode.appendChild(SyntaxKey::Expression).appendChild(SyntaxKey::Object);
         varParamNode.appendChild(SyntaxKey::Attribute, V_VARIADIC);
         varParamNode.appendChild(SyntaxKey::identifier, "$x");
      }
      else {
         SyntaxNode varParamNode = operationNode.appendChild(SyntaxKey::Expression).appendChild(SyntaxKey::Object);
         varParamNode.appendChild(SyntaxKey::Attribute, V_VARIADIC);
         varParamNode.appendChild(SyntaxKey::identifier, "$x");
      };
   }

   return true;
}

static inline bool isSealedMethod(ClassInfo& info, mssg_t message)
{
   auto methodInfo = info.methods.get(message);

   return (methodInfo.hints & MethodHint::Mask) == MethodHint::Sealed;
}

void Compiler::injectVirtualMultimethod(SyntaxNode classNode, SyntaxKey methodType, Scope& scope,
   ref_t targetRef, ClassInfo& info, mssg_t message, bool inherited, TypeInfo outputInfo,
   Visibility visibility, int nillableArgs)
{
   bool isExtension = test(info.header.flags, elExtension);

   mssg_t resendMessage = message;
   ref_t  resendTarget = 0;

   ref_t actionRef, flags;
   pos_t argCount;
   decodeMessage(message, actionRef, argCount, flags);

   info.attributes.exclude({ message, ClassAttribute::SingleDispatch });

   // try to resolve an argument list in run-time if it is only a single dispatch and argument list is not weak
   // !! temporally do not support variadic arguments
   if (isSingleDispatch(classNode, methodType, message, resendMessage)) {
      bool sealedMethod = isSealedMethod(info, resendMessage);
      if (injectVirtualStrongTypedMultimethod(classNode, methodType, scope, message, resendMessage,
         outputInfo, visibility, isExtension, nillableArgs, sealedMethod))
      {
         // mark the message as a signle dispatcher if the class is sealed / closed / class class
         // or the method is sealed
         // and default multi-method was not explicitly declared
         if (testany(info.header.flags, elClosed | elClassClass) || sealedMethod)
            info.attributes.add({ message, ClassAttribute::SingleDispatch }, resendMessage);
      }
      else if (actionRef) {
         // if it is a generic single dispatch
         injectVirtualMultimethod(classNode, methodType, scope, message, resendMessage, resendTarget,
            outputInfo, visibility, isExtension, sealedMethod);

         info.attributes.add({ message, ClassAttribute::SingleDispatch }, resendMessage);
      }
   }
   else {
      if (inherited) {
         // if virtual multi-method handler is overridden
         // redirect to the parent one
         resendTarget = info.header.parentRef;
      }
      else if (methodType == SyntaxKey::Constructor && actionRef == getAction(scope.moduleScope->buildins.constructor_message) && argCount == 1) {
         // conversion constructor multi-method is a special case
         // instead of redirecting to the most generic handler
         // it should try to typecast the argument

         ref_t typeRef = retrieveTypeRef(*scope.moduleScope, targetRef);

         ref_t signRef = scope.module->mapSignature(&typeRef, 1, false);
         actionRef = scope.module->mapAction(CAST_MESSAGE, signRef, false);
         resendMessage = encodeMessage(actionRef, 1, CONVERSION_MESSAGE);
      }
      else {
         ref_t dummy = 0;
         ustr_t actionName = scope.module->resolveAction(actionRef, dummy);

         ref_t signatureLen = 0;
         ref_t signatures[ARG_COUNT] = {};

         pos_t firstArg = test(flags, FUNCTION_MESSAGE) ? 0 : 1;
         for (pos_t i = firstArg; i < argCount; i++) {
            signatures[signatureLen++] = scope.moduleScope->buildins.superReference;
         }
         ref_t signRef = scope.module->mapAction(actionName,
            scope.module->mapSignature(signatures, signatureLen, false), false);

         resendMessage = encodeMessage(signRef, argCount, flags);
      }

      injectVirtualMultimethod(classNode, methodType, scope, message, resendMessage, resendTarget,
         outputInfo, visibility, isExtension, isSealedMethod(info, resendMessage));
   }
}

void Compiler::injectVirtualMultimethod(SyntaxNode classNode, SyntaxKey methodType, Scope& scope, mssg_t message,
   mssg_t resendMessage, ref_t resendTarget, TypeInfo outputInfo, Visibility visibility, bool isExtension, bool isSealed)
{
   SyntaxNode methodNode = newVirtualMultimethod(classNode, methodType, message, visibility, isExtension, isSealed);
   methodNode.appendChild(SyntaxKey::Autogenerated, -1); // -1 indicates autogenerated multi-method

   if (outputInfo.typeRef)
      addTypeInfo(scope, methodNode, SyntaxKey::OutputInfo, outputInfo);

   if (message == resendMessage) {
      SyntaxNode dispatchOp = methodNode.appendChild(SyntaxKey::RedirectDispatch);
      if (resendTarget)
         dispatchOp.appendChild(SyntaxKey::Target, resendTarget);
   }
   else methodNode.appendChild(SyntaxKey::RedirectDispatch, resendMessage);
}

void Compiler::injectVirtualTryDispatch(SyntaxNode classNode, SyntaxKey methodType,
   mssg_t message, mssg_t dispatchMessage, ref_t originalTarget)
{
   SyntaxNode methodNode = newVirtualMethod(classNode, methodType, message, Visibility::Public, false);
   methodNode.appendChild(SyntaxKey::Autogenerated, -1); // -1 indicates autogenerated method

   SyntaxNode dispatchOp = methodNode.appendChild(SyntaxKey::RedirectTryDispatch, dispatchMessage);
   if (originalTarget)
      dispatchOp.appendChild(SyntaxKey::Target, originalTarget);
}

void Compiler::injectVirtualTryDispatch(SyntaxNode classNode, SyntaxKey methodType, ClassInfo& info,
   mssg_t message, mssg_t dispatchMessage, bool inherited)
{
   ref_t originalTarget = 0;
   if (inherited) {
      // if virtual multi-method handler is overridden
      // redirect to the parent one
      originalTarget = info.header.parentRef;
   }

   injectVirtualTryDispatch(classNode, methodType, message, dispatchMessage, originalTarget);
}

void Compiler::injectInitializer(SyntaxNode classNode, SyntaxKey methodType, mssg_t message)
{
   SyntaxNode methodNode = classNode.appendChild(methodType, message);
   methodNode.appendChild(SyntaxKey::Hints, (ref_t)MethodHint::Initializer);
   methodNode.appendChild(SyntaxKey::Autogenerated);

   methodNode.appendChild(SyntaxKey::FieldInitializer); // NOTE : it is a place holder
}

void Compiler::injectStrongRedirectMethod(Scope& scope, SyntaxNode classNode, SyntaxKey methodType, ref_t reference, mssg_t message,
   mssg_t redirectMessage, TypeInfo outputInfo)
{
   SyntaxNode methodNode = classNode.appendChild(methodType, message);
   addTypeInfo(scope, methodNode, SyntaxKey::OutputInfo, outputInfo);

   SyntaxNode resendNode = methodNode.appendChild(SyntaxKey::DirectResend, redirectMessage);
   resendNode.appendChild(SyntaxKey::Target, reference);
}

void Compiler::injectDefaultConstructor(ClassScope& scope, SyntaxNode node,
   bool protectedOne, bool withClearOption)
{
   mssg_t message = protectedOne ? scope.moduleScope->buildins.protected_constructor_message
      : scope.moduleScope->buildins.constructor_message;
   MethodHint hints = (MethodHint)((ref_t)MethodHint::Constructor | (ref_t)MethodHint::Normal);
   if (protectedOne)
      hints = (ref_t)hints | MethodHint::Protected;

   SyntaxNode methodNode = node.appendChild(SyntaxKey::Constructor, message);
   methodNode.appendChild(SyntaxKey::Autogenerated);
   methodNode.appendChild(SyntaxKey::Hints, (ref_t)hints);

   addTypeInfo(scope, methodNode, SyntaxKey::OutputInfo, { scope.reference });

   if (withClearOption)
      methodNode.appendChild(SyntaxKey::FillingAttr);
}

void Compiler :: injectCastDispacher(Scope& scope, SyntaxNode classNode, mssg_t message, ref_t targetRef)
{
   SyntaxNode methNode = classNode.appendChild(SyntaxKey::StaticMethod, message);
   methNode.appendChild(SyntaxKey::Autogenerated, -1); // -1 indicates autogenerated method
   methNode.appendChild(SyntaxKey::Hints, (ref_t)MethodHint::Sealed);

   methNode
      .appendChild(SyntaxKey::RedirectCastDispatch, scope.moduleScope->buildins.dispatchNCastReference)
      .appendChild(SyntaxKey::OutputInfo, targetRef);
}

void Compiler::injectVirtualReturningMethod(Scope& scope, SyntaxNode classNode,
   mssg_t message, ustr_t retVar, TypeInfo outputTypeInfo)
{
   SyntaxNode methNode = classNode.appendChild(SyntaxKey::Method, message);
   methNode.appendChild(SyntaxKey::Autogenerated, -1); // -1 indicates autogenerated method
   methNode.appendChild(SyntaxKey::Hints, (ref_t)MethodHint::Sealed | (ref_t)MethodHint::Conversion);

   if (outputTypeInfo.typeRef)
      addTypeInfo(scope, methNode, SyntaxKey::OutputInfo, outputTypeInfo);

   SyntaxNode exprNode = methNode.appendChild(SyntaxKey::ReturnExpression).appendChild(SyntaxKey::Expression);
   //exprNode.appendNode(lxAttribute, V_NODEBUGINFO);
   exprNode.appendChild(SyntaxKey::Object).appendChild(SyntaxKey::identifier, retVar);
}

void Compiler :: injectNestedExtension(SyntaxNode extNode)
{
   SyntaxNode ownerNode = extNode.parentNode();

   // COMPILER MAGIC : create a nested extension
   SyntaxNode extensionScope = ownerNode.appendChild(SyntaxKey::Class);
   extensionScope.appendChild(SyntaxKey::Attribute, V_EXTENSION);
   extensionScope.appendChild(SyntaxKey::Attribute, V_PUBLIC);
   extensionScope.appendChild(SyntaxKey::Name).appendChild(SyntaxKey::identifier, "__extension");

   // COMPILER MAGIC : move extension methods into the nested extension
   while (extNode != SyntaxKey::None) {
      SyntaxNode next = extNode.nextNode();

      SyntaxNode attrNode = SyntaxTree::gotoChild(extNode, SyntaxKey::Attribute, V_EXTENSION);
      if (extNode == SyntaxKey::Method && attrNode != SyntaxKey::None) {
         attrNode.setArgumentValue(0);

         extensionScope.mergeNodes(extNode);
      }

      extNode = next;
   }
}

void Compiler :: injectNestedTemplateExtension(SyntaxNode extNode)
{
   SyntaxNode ownerNode = extNode.parentNode();

   int index = 0;

   while (extNode != SyntaxKey::None) {
      SyntaxNode next = extNode.nextNode();

      SyntaxNode attrNode = SyntaxTree::gotoChild(extNode, SyntaxKey::Attribute, V_EXTENSION);
      if (extNode == SyntaxKey::Method && attrNode != SyntaxKey::None) {
         SyntaxNode argBlock = extNode.findChild(SyntaxKey::MethodArgBlock);

         IdentifierString signName("t_ext");
         signName.appendInt(++index);

         SyntaxNode extensionScope = ownerNode.appendChild(SyntaxKey::ExtensionTemplate);
         extensionScope.appendChild(SyntaxKey::Attribute, V_EXTENSION);
         extensionScope.appendChild(SyntaxKey::Attribute, V_PUBLIC);
         extensionScope.appendChild(SyntaxKey::Name).appendChild(SyntaxKey::identifier, *signName);

         // copy template args
         SyntaxNode current = argBlock.firstChild();
         while (current == SyntaxKey::TemplateArg) {
            SyntaxNode arg = extensionScope.appendChild(SyntaxKey::TemplateArg);
            SyntaxTreeWriter writer(arg);
            SyntaxTree::copyNodeSafe(writer, current);

            current = current.nextNode();
         }

         argBlock.setKey(SyntaxKey::Commented);

         attrNode.setArgumentValue(0);

         extensionScope.mergeNodes(extNode);
      }
      extNode = next;
   }
}

void Compiler :: generateOverloadListMember(ModuleScopeBase& scope, ref_t listRef, ref_t classRef,
   mssg_t messageRef, MethodHint type)
{
   MemoryWriter metaWriter(scope.module->mapSection(listRef | mskConstArray, false));
   if (metaWriter.position() == 0) {
      metaWriter.writeDReference(0, messageRef);
      switch (type) {
         case MethodHint::Sealed:
            metaWriter.writeDReference(classRef | mskVMTMethodAddress, messageRef);
            break;
         case MethodHint::Fixed:
            metaWriter.writeDReference(classRef | mskVMTMethodOffset, messageRef);
            break;
         case MethodHint::ByIndex:
            metaWriter.writeDReference(classRef | mskHMTMethodOffset, messageRef);
            break;
         default:
            metaWriter.writeDWord(0);
            break;
      }
      metaWriter.writeDWord(0);
   }
   else {
      if (type == MethodHint::Normal) {
         metaWriter.insertDWord(0, 0);
      }
      else metaWriter.insertDWord(0, messageRef);

      metaWriter.insertDWord(0, messageRef);
      metaWriter.Memory()->addReference(0, 0);
      switch (type) {
         case MethodHint::Sealed:
            metaWriter.Memory()->addReference(classRef | mskVMTMethodAddress, 4);
            break;
         case MethodHint::Fixed:
            metaWriter.Memory()->addReference(classRef | mskVMTMethodOffset, 4);
            break;
         case MethodHint::ByIndex:
            metaWriter.Memory()->addReference(classRef | mskHMTMethodOffset, 4);
            break;
         default:
         break;
      }
   }
}

static inline void injectParameters(Compiler::Scope& scope, SyntaxNode methodNode, ref_t signRef, mssg_t message, int nillableArgs)
{
   if (signRef) {
      ref_t signatures[ARG_COUNT];
      size_t len = scope.module->resolveSignature(signRef, signatures);

      String<char, 10> arg;
      for (size_t i = 0; i < len; i++) {
         bool nillable = (nillableArgs & 1) == 1;
         nillableArgs >>= 1;

         arg.copy("$");
         arg.appendInt((int)i);

         SyntaxNode param = methodNode.appendChild(SyntaxKey::Parameter);
         param.appendChild(nillable ? SyntaxKey::NullableType : SyntaxKey::Type, signatures[i]);
         SyntaxNode nameParam = param.appendChild(SyntaxKey::Name);
         nameParam.appendChild(SyntaxKey::identifier, arg.str());
      }
   }
   else {
      pos_t startIndex = test(message, FUNCTION_MESSAGE) ? 0 : 1;

      pos_t len = getArgCount(message);
      String<char, 10> arg;
      for (pos_t i = startIndex; i < len; i++) {
         arg.copy("$");
         arg.appendInt(i);

         SyntaxNode param = methodNode.appendChild(SyntaxKey::Parameter);
         SyntaxNode nameParam = param.appendChild(SyntaxKey::Name);
         nameParam.appendChild(SyntaxKey::identifier, arg.str());
      }
   }
}

static inline void injectArguments(/*Compiler::Scope& scope, */SyntaxNode opNode, mssg_t message)
{
   pos_t startIndex = test(message, FUNCTION_MESSAGE) ? 0 : 1;

   pos_t len = getArgCount(message);
   String<char, 10> arg;
   for (pos_t i = startIndex; i < len; i++) {
      arg.copy("$");
      arg.appendInt(i);

      opNode.appendChild(SyntaxKey::Expression).appendChild(SyntaxKey::Object).appendChild(SyntaxKey::identifier, arg.str());
   }
}

void Compiler::injectMethodInvoker(Scope& scope, SyntaxNode classNode, mssg_t message, SyntaxKey targetKey, ustr_t targetArg)
{
   SyntaxNode methodNode = classNode.appendChild(SyntaxKey::ClosureBlock);

   ref_t actionRef = getAction(message);
   ref_t signRef = 0;
   scope.module->resolveAction(actionRef, signRef);

   injectParameters(scope, methodNode, signRef, message, 0);

   SyntaxNode body = methodNode.appendChild(SyntaxKey::ReturnExpression).appendChild(SyntaxKey::Expression);
   SyntaxNode opNode = body.appendChild(((message & PREFIX_MESSAGE_MASK) == PROPERTY_MESSAGE) ? SyntaxKey::PropertyOperation : SyntaxKey::MessageOperation);
   opNode.appendChild(SyntaxKey::Object).appendChild(targetKey, targetArg);
   opNode.appendChild(SyntaxKey::Message, message);

   injectArguments(/*scope, */opNode, message);
}

static inline SyntaxNode findAutigeneratedNode(SyntaxNode& node)
{
   SyntaxNode current = node.parentNode();
   while (current != SyntaxKey::None) {
      if (current.existChild(SyntaxKey::Autogenerated))
         return current.findChild(SyntaxKey::Autogenerated);

      current = current.parentNode();
   }

   return {};
}

void Compiler :: injectVirtualDispatchMethod(Scope& scope, SyntaxNode classNode, mssg_t message, TypeInfo outputType, int nillableArgs, 
   SyntaxNode targetTerminalNode)
{
   SyntaxNode methodNode = classNode.appendChild(SyntaxKey::Method, message);
   // HOTFIX : indicating virtual interface dispatcher, to ignore byref handler optimization
   methodNode.appendChild(SyntaxKey::Attribute, V_INTERFACE_DISPATCHER);

   if (outputType.typeRef)
      methodNode.appendChild(outputType.nillable ? SyntaxKey::NullableType : SyntaxKey::Type, outputType.typeRef);

   if (nillableArgs)
      methodNode.appendChild(SyntaxKey::NillableInfo, nillableArgs);

   ref_t actionRef = getAction(message);
   ref_t signRef = 0;
   scope.module->resolveAction(actionRef, signRef);

   injectParameters(scope, methodNode, signRef, message, nillableArgs);

   SyntaxNode body = methodNode.appendChild(SyntaxKey::Redirect);   
   SyntaxNode objNode = body
      .appendChild(SyntaxKey::Expression)
      .appendChild(SyntaxKey::Object);

   SyntaxTreeWriter terminalWriter(objNode);
   SyntaxTree::copyNodeSafe(terminalWriter, targetTerminalNode, true);

   if (!targetTerminalNode.existChild(SyntaxKey::Row)) {
      // if there is not terminal info - try to find the template declaration one
      SyntaxNode coordTerminal = findAutigeneratedNode(targetTerminalNode).firstChild(SyntaxKey::TerminalMask);
      if (coordTerminal != SyntaxKey::None) {
         SyntaxNode terminalNode = objNode.firstChild(SyntaxKey::TerminalMask);
         SyntaxTreeWriter coordWriter(terminalNode);
         SyntaxTree::copyNodeSafe(coordWriter, coordTerminal);
      }         
   }
}

ref_t Compiler::generateExtensionTemplate(ModuleScopeBase& scope, ref_t templateRef, size_t argumentLen, ref_t* arguments,
   /*ustr_t ns,*/ ExtensionMap * outerExtensionList)
{
   TemplateTypeList typeList;
   for (size_t i = 0; i < argumentLen; i++)
      typeList.add(arguments[i]);

   // HOTFIX : generate a temporal template to pass the type
   SyntaxTree dummyTree;
   List<SyntaxNode> parameters({});
   declareTemplateParameters(scope.module, typeList, dummyTree, parameters);

   return _templateProcessor->generateClassTemplate(scope,
      templateRef, parameters, false, outerExtensionList);
}

static inline int retrieveIndex(List<mssg_t>& list, mssg_t multiMethod)
{
   return list.retrieveIndex<mssg_t>(multiMethod, [](mssg_t arg, ref_t current)
      {
         return current == arg;
      });
}

static inline void saveAsPreloaded(CompilerLogic* logic, ustr_t ns, ModuleBase* module, ref_t ref, ref_t mask)
{
   IdentifierString preloadedListName;
   if (!ns.empty()) {
      preloadedListName.append(ns);
   }
   else preloadedListName.append("'");

   preloadedListName.append(META_PREFIX);
   preloadedListName.append(PRELOADED_FORWARD);

   ref_t dictionaryRef = module->mapReference(*preloadedListName);

   MemoryBase* dictionary = module->mapSection(dictionaryRef | mskTypeListRef, false);

   logic->writeArrayEntry(dictionary, ref | mask);
}

void Compiler::declareModuleExtensionDispatcher(NamespaceScope& scope, SyntaxNode node)
{
   List<mssg_t>         genericMethods(0);
   ClassInfo::MethodMap methods({});
   ResolvedMap          targets(0);

   auto it = scope.declaredExtensions.start();
   while (!it.eof()) {
      decltype(auto) extInfo = *it;
      mssg_t genericMessage = it.key();

      ustr_t refName = scope.module->resolveReference(extInfo.value1);
      if (isWeakReference(refName)) {
         if (NamespaceString::compareNs(refName, *scope.nsName)) {
            // if the extension is declared in the module namespace
            // add it to the list to be generated

            if (retrieveIndex(genericMethods, genericMessage) == -1)
               genericMethods.add(genericMessage);

            methods.add(extInfo.value2, { false, 0, 0, 0, genericMessage | FUNCTION_MESSAGE, 0, 0 });
            targets.add(extInfo.value2, extInfo.value1);
         }
      }

      it++;
   }

   if (genericMethods.count() > 0) {
      // if there are extension methods in the namespace
      ref_t extRef = scope.moduleScope->mapAnonymous();
      ClassScope classScope(&scope, extRef, Visibility::Private, false);
      declareClassParent(classScope.info.header.parentRef, classScope, {});
      classScope.extensionDispatcher = true;
      classScope.info.header.classRef = classScope.reference;
      classScope.extensionClassRef = scope.moduleScope->buildins.superReference;
      generateClassFlags(classScope, elExtension | elSealed | elAutoLoaded);

      for (auto g_it = genericMethods.start(); !g_it.eof(); ++g_it) {
         mssg_t genericMessage = *g_it;

         _logic->injectMethodOverloadList(this, *scope.moduleScope,
            MethodHint::Sealed, genericMessage | FUNCTION_MESSAGE, methods,
            classScope.info.attributes, &targets, targetResolver, ClassAttribute::ExtOverloadList);
      }

      classScope.save();

      // build the class tree
      node.appendChild(SyntaxKey::Class, extRef);

      // save as preloaded class
      saveAsPreloaded(_logic, *scope.nsName, scope.module, extRef, mskVMTRef);
   }
}

// --- Compiler::Namespace ---
Compiler::Namespace::Namespace(Compiler* compiler, ModuleScopeBase* moduleScope, ErrorProcessor* errorProcessor, CompilerLogic* compilerLogic,
   ExtensionMap* outerExtensionList)
   : CommonHelper(compiler), scope(moduleScope, errorProcessor, compilerLogic, outerExtensionList)
{
}

Compiler::Namespace::Namespace(Compiler* compiler, NamespaceScope* parent)
   : CommonHelper(compiler), scope(parent)
{
}

void Compiler::Namespace::declare(SyntaxNode node, bool withMembers)
{
   // declare namespace
   declareNamespace(node, true, true);
   scope.moduleScope->newNamespace(*scope.nsName);

   // declare all module members - map symbol identifiers
   declareMemberIdentifiers(node);

   bool dummy = false;
   if (withMembers)
      declareMembers(node, dummy, true);
}

void Compiler::Namespace::declareNamespace(SyntaxNode node, bool ignoreImport, bool ignoreExtensions)
{
   // load the namespace name if available
   SyntaxNode nameNode = node.findChild(SyntaxKey::Name);
   if (nameNode == SyntaxKey::Name) {
      if (scope.nsName.length() > 0)
         scope.nsName.append('\'');

      scope.nsName.append(nameNode.firstChild(SyntaxKey::TerminalMask).identifier());
   }

   if (!ignoreExtensions) {
      // HOTFIX : load the module internal and public extensions
      compiler->loadExtensions(scope, false);
      compiler->loadExtensions(scope, true);
   }

   SyntaxNode current = node.firstChild();
   while (current != SyntaxKey::None) {
      switch (current.key) {
         case SyntaxKey::SourcePath:
            scope.sourcePath.copy(current.identifier());
            break;
         case SyntaxKey::Import:
            if (!ignoreImport) {
               bool duplicateInclusion = false;
               ustr_t name = current.findChild(SyntaxKey::Name).firstChild(SyntaxKey::TerminalMask).identifier();
               if (scope.moduleScope->includeNamespace(scope.importedNs, name, duplicateInclusion)) {
                  if (!ignoreExtensions) {
                     compiler->importExtensions(scope, name);                     
                  }                     
                  else compiler->declareImportedMetaInfo(scope, current, name);
               }
               else if (duplicateInclusion) {
                  scope.raiseWarning(WARNING_LEVEL_1, wrnDuplicateInclude, current.findChild(SyntaxKey::Name));

                  // HOTFIX : comment out, to prevent duplicate warnings
                  current.setKey(SyntaxKey::Idle);
               }
               else {
                  scope.raiseWarning(WARNING_LEVEL_1, wrnUnknownModule, current.findChild(SyntaxKey::Name));
                  current.setKey(SyntaxKey::Idle); // remove the node, to prevent duplicate warnings
               }
            }
            break;
         case SyntaxKey::Shortcut:
            if (!ignoreImport) {
               compiler->declareShortcut(scope, current);
            }
            break;
         default:
            // to make compiler happy
            break;
      }

      current = current.nextNode();
   }
}

void Compiler::Namespace::declareMemberIdentifiers(SyntaxNode node)
{
   SyntaxNode current = node.firstChild();
   while (current != SyntaxKey::None) {
      switch (current.key) {
         case SyntaxKey::Namespace:
         {
            Namespace subNamespace(compiler, &scope);
            subNamespace.declare(current, false);
            break;
         }
         case SyntaxKey::Symbol:
         {
            SymbolScope symbolScope(&scope, 0, scope.defaultVisibility, compiler->_withDebugInfo);
            compiler->declareSymbolAttributes(symbolScope, current, true);

            SyntaxNode name = current.findChild(SyntaxKey::Name);

            ref_t reference = compiler->mapNewTerminal(symbolScope, nullptr, name, nullptr, symbolScope.visibility);
            symbolScope.module->mapSection(reference | mskSymbolRef, false);

            current.setArgumentReference(reference);
            break;
         }
         case SyntaxKey::Class:
         {
            ClassScope classScope(&scope, 0, scope.defaultVisibility, compiler->_withDebugInfo);

            ref_t flags = classScope.info.header.flags;
            bool externalOp = false;
            compiler->declareClassAttributes(classScope, current, flags, externalOp);

            SyntaxNode name = current.findChild(SyntaxKey::Name);
            if (current.arg.reference == INVALID_REF) {
               // if it is a template based class - its name was already resolved
               classScope.reference = current.findChild(SyntaxKey::Name).arg.reference;
            }
            else classScope.reference = compiler->mapNewTerminal(classScope, nullptr,
               name, nullptr, classScope.visibility);

            if (externalOp) {
               classScope.module->mapSection(classScope.reference | mskProcedureRef, false);
            }
            else classScope.module->mapSection(classScope.reference | mskSymbolRef, false);

            current.setArgumentReference(classScope.reference);
            break;
         }
         case SyntaxKey::ElseIfCondStatement:
         case SyntaxKey::CondStatement:
            if (!compiler->evalCondStatement(scope, current)) {
               compiler->skipCondStatement(current);
               continue;
            }
            break;
         case SyntaxKey::ElseCondStatement:
            compiler->skipCondStatement(current);
            break;
         default:
            // to make compiler happy
            break;
      }

      current = current.nextNode();
   }
}

bool Compiler::Namespace::declareMembers(SyntaxNode node, bool& repeatMode, bool forced)
{
   bool declared = false;
   SyntaxNode current = node.firstChild();
   while (current != SyntaxKey::None) {
      switch (current.key) {
         case SyntaxKey::Namespace:
         {
            Namespace subNamespace(compiler, &scope);
            subNamespace.declareNamespace(current, false, true);

            declared |= subNamespace.declareMembers(current, repeatMode, forced);
            break;
         }
         case SyntaxKey::Symbol:
         {
            Symbol symbol(compiler, &scope, current.arg.reference, scope.defaultVisibility);
            if (!symbol.isDeclared()) {
               compiler->declareSymbol(symbol.scope, current);

               declared = true;
            }
            break;
         }
         case SyntaxKey::Class:
         {
            Class classHelper(compiler, &scope, current.arg.reference, scope.defaultVisibility, compiler->_withDebugInfo);
            if (!classHelper.isDeclared()) {
               if (classHelper.isParentDeclared(current) || forced) {
                  classHelper.declare(current);

                  declared = true;
               }
               else repeatMode = true;
            }
            break;
         }
         case SyntaxKey::MetaExpression:
         {
            MetaScope metaScope(&scope, Scope::ScopeLevel::Namespace);

            compiler->evalStatement(metaScope, current);
            current.setKey(SyntaxKey::Idle);
            break;
         }
         case SyntaxKey::Template:
         case SyntaxKey::ExtensionTemplate:
         {
            TemplateScope templateScope(&scope, 0, scope.defaultVisibility, compiler->_withDebugInfo);
            compiler->declareTemplateClass(templateScope, current);
            break;
         }
         case SyntaxKey::TemplateCode:
         case SyntaxKey::InlineTemplateExpr:
         {
            TemplateScope templateScope(&scope, 0, scope.defaultVisibility, compiler->_withDebugInfo);
            compiler->declareTemplateCode(templateScope, current);
            break;
         }
         case SyntaxKey::MetaDictionary:
            compiler->declareDictionary(scope, current, Visibility::Public, Scope::ScopeLevel::Namespace, false);
            break;
         case SyntaxKey::SharedMetaDictionary:
            compiler->declareDictionary(scope, current, Visibility::Public, Scope::ScopeLevel::Namespace, true);
            break;
         case SyntaxKey::ImportStatement:
            if (compiler->declareImport(scope, current)) {
               current.setKey(SyntaxKey::Idle);
            }
            else scope.raiseError(errInvalidSyntax, current);
            break;
         default:
            // to make compiler happy
            break;
      }

      current = current.nextNode();
   }

   if (scope.declaredExtensions.count() > 0) {
      compiler->declareModuleExtensionDispatcher(scope, node);

      scope.declaredExtensions.clear();
   }

   return declared;
}

// --- Compiler::Symbol ---
Compiler::Symbol::Symbol(Namespace& ns, ref_t reference, Visibility visibility)
   : Symbol(ns.compiler, &ns.scope, reference, visibility)
{
}

Compiler::Symbol::Symbol(Compiler* compiler, NamespaceScope* parent, ref_t reference, Visibility visibility)
   : CommonHelper(compiler), scope(parent, reference, visibility, compiler->_withDebugInfo)
{
}

// --- Compiler::Class ---
Compiler::Class::Class(Compiler* compiler, Scope* parent, ref_t reference, Visibility visibility, bool debugInfo)
   : CommonHelper(compiler), scope(parent, reference, visibility, debugInfo), nestedMode(false)
{
}

Compiler::Class::Class(Namespace& ns, ref_t reference, Visibility visibility, bool debugInfo)
   : CommonHelper(ns.compiler), scope(&ns.scope, reference, visibility, debugInfo), nestedMode(false)
{
}

bool Compiler::Class :: isParentDeclared(SyntaxNode node)
{
   bool extensionDeclaration = isExtensionDeclaration(node);
   SyntaxNode parentNode = node.findChild(SyntaxKey::Parent);
   if (parentNode == SyntaxKey::None)
      return true;

   SyntaxNode child = parentNode.firstChild();
   if (child != SyntaxKey::TemplateType && child != SyntaxKey::ParameterizedPostfix && child != SyntaxKey::None) {
      ref_t parentRef = compiler->resolveStrongTypeAttribute(scope, child,
         extensionDeclaration ? (TAttr::DeclarationMode | TAttr::AllowSingleton) : TAttr::DeclarationMode).typeRef;

      return scope.moduleScope->isDeclared(parentRef);
   }

   return true;
}

void Compiler::Class::declare(SyntaxNode node)
{
   bool extensionDeclaration = isExtensionDeclaration(node);
   resolveClassPostfixes(node, extensionDeclaration);

   // HOTFIX : remove inherited loadable attribute
   scope.info.attributes.exclude({ 0, ClassAttribute::RuntimeLoadable });

   bool externalOp = false;
   ref_t declaredFlags = 0;
   compiler->declareClassAttributes(scope, node, declaredFlags, externalOp);

   // HOTFIX : special case - external callback
   if (externalOp) {
      node.setKey(SyntaxKey::ExternalFunction);

      SymbolInfo procInfo(SymbolType::Procedure, node.arg.reference, 0, false);
      SymbolScope::saveSymbolInfo(scope.moduleScope->module, procInfo, node.arg.reference);

      return;
   }

   // NOTE : due to implementation the field meta information should be analyzed before
   // declaring VMT
   compiler->declareFieldMetaInfos(scope, node);

   bool withConstructors = false;
   bool withDefConstructor = false;
   compiler->declareVMT(scope, node, withConstructors, withDefConstructor,
      false, false, test(declaredFlags, elTemplatebased));

   // NOTE : generateClassDeclaration should be called for the proper class before a class class one
   //        due to dynamic array implementation (auto-generated default constructor should be removed)
   compiler->generateClassDeclaration(scope, node, declaredFlags);

   if (compiler->_logic->isRole(scope.info.header.flags)) {
      // class is its own class class
      scope.info.header.classRef = scope.reference;
   }
   else {
      // define class class name
      IdentifierString classClassName(scope.moduleScope->resolveFullName(scope.reference));
      classClassName.append(CLASSCLASS_POSTFIX);

      scope.info.header.classRef = scope.moduleScope->mapFullReference(*classClassName);
   }

   // if it is a super class validate it, generate built-in attributes
   if (scope.reference == scope.moduleScope->buildins.superReference) {
      compiler->validateSuperClass(scope, node);
   }

   if (scope.visibility == Visibility::Public && !testany(scope.info.header.flags, elNestedClass | elTemplatebased))
      scope.info.attributes.add({ 0, ClassAttribute::RuntimeLoadable }, INVALID_REF);

   // save declaration
   scope.save();

   // declare class class if it available
   if (scope.info.header.classRef != scope.reference && scope.info.header.classRef != 0) {
      //ClassScope classClassScope((NamespaceScope*)scope.parent, scope.info.header.classRef, scope.visibility, scope.withDebugInfo);

      ClassClassScope classClassScope((NamespaceScope*)scope.parent, scope.info.header.classRef, scope.visibility,
         &scope.info, scope.reference, scope.withDebugInfo);

      if (!withDefConstructor && !scope.abstractMode && !test(scope.info.header.flags, elDynamicRole)) {
         // if default constructor has to be created
         compiler->injectDefaultConstructor(scope, node, withConstructors,
            test(scope.info.header.flags, elStructureRole));
      }

      declareClassClass(classClassScope, node, scope.info.header.parentRef);

      // HOTFIX : if the default constructor is private - a class cannot be inherited
      if (withDefConstructor
         && classClassScope.info.methods.exist(scope.moduleScope->buildins.constructor_message | STATIC_MESSAGE))
      {
         scope.info.header.flags |= elFinal;
         scope.save();
      }
   }
}

void Compiler::Class :: compile(BuildTreeWriter& writer, NamespaceScope& ns, SyntaxNode node)
{
   // HOTFIX : if the extension target is template, make sure it is compiled
   if (scope.extensionClassRef != 0)
      validateClassParent(node);

   compiler->compileClass(writer, scope, node);

   // compile class class if it available
   if (scope.info.header.classRef != scope.reference && scope.info.header.classRef != 0) {
      ClassClassScope classClassScope(&ns, scope.info.header.classRef, scope.visibility,
         &scope.info, scope.reference, scope.withDebugInfo);
      ns.moduleScope->loadClassInfo(classClassScope.info, classClassScope.reference, false);

      if (test(scope.info.header.flags, elTemplatebased))
         classClassScope.info.header.flags |= elTemplatebased;

      compiler->compileClassClass(writer, classClassScope, scope, node);
   }
}

void Compiler::Class :: validateClassParent(SyntaxNode node)
{
   SyntaxNode parentNode = node.findChild(SyntaxKey::Parent);
   if (parentNode.firstChild() == SyntaxKey::TemplateType) {
      // NOTE : if the extension target is a template, it was only declared at this point
      // the template must be compiled before it will be used further
      compiler->resolveStrongTypeAttribute(scope, parentNode.firstChild(), TAttr::None);
   }
}

void Compiler::Class::resolveClassPostfixes(SyntaxNode node, bool extensionMode)
{
   ref_t parentRef = 0;

   // analizing class postfixes : if it is a parrent, template or inline template
   SyntaxNode parentNode = {};
   SyntaxNode current = node.firstChild();
   while (current != SyntaxKey::None) {
      switch (current.key) {
         case SyntaxKey::InlineTemplate:
            if (!compiler->importInlineTemplate(scope, current, INLINE_PREFIX, node)) {
               // check if it a parameterized template without arguments
               if (!compiler->importParameterizedTemplate(scope, current, node))
                  scope.raiseError(errUnknownTemplate, current);
            }
            break;
         case SyntaxKey::Parent:
         {
            SyntaxNode child = current.firstChild();
            if (child == SyntaxKey::TemplateType) {
               if (compiler->importTemplate(scope, child, node, true)) {
                  // try to import as weak template
               }
               else if (!parentRef) {
                  parentNode = current;

                  parentRef = compiler->resolveStrongTypeAttribute(scope, child, 
                     extensionMode ? (TAttr::DeclarationMode | TAttr::AllowSingleton) : TAttr::None).typeRef;
               }
               else if (!compiler->importTemplate(scope, child, node, false))
                  scope.raiseError(errUnknownTemplate, current);
            }
            else if (child == SyntaxKey::ParameterizedPostfix) {
               if (!compiler->importParameterizedTemplate(scope, child, node))
                  scope.raiseError(errUnknownTemplate, current);
            }
            else if (!parentRef) {
               parentNode = current;

               parentRef = compiler->resolveStrongTypeAttribute(scope, child, 
                  extensionMode ? (TAttr::DeclarationMode | TAttr::AllowSingleton) : TAttr::None).typeRef;
            }
            else scope.raiseError(errInvalidSyntax, current);

            break;
         }
         case SyntaxKey::IncludeStatement:
            if (!compiler->includeBlock(scope, current.firstChild(), node))
               scope.raiseError(errUnknownTemplate, current);
            break;
         default:
            break;
      }
      //else if (!parentRef) {
      //   parentNode = baseNode;

      //   parentRef = resolveStrongTypeAttribute(scope, baseNode.firstChild(), extensionMode);
      //}

      current = current.nextNode();
   }

   if (scope.info.header.parentRef == scope.reference) {
      // if it is a super class
      if (parentRef != 0) {
         scope.raiseError(errInvalidSyntax, parentNode);
      }
   }
   else if (parentRef == 0) {
      parentRef = scope.info.header.parentRef;
   }

   if (extensionMode) {
      //COMPLIER MAGIC : treat the parent declaration in the special way for the extension
      //NOTE : in nested mode, if the extension target is missing - it is an owner class
      if (nestedMode && parentRef == scope.info.header.parentRef) {
         ClassScope* ownerScope = Scope::getScope<ClassScope>(*scope.parent, Scope::ScopeLevel::Class);
         assert(ownerScope != nullptr);
         scope.extensionClassRef = ownerScope->reference;
      }
      else scope.extensionClassRef = parentRef;

      compiler->declareClassParent(scope.moduleScope->buildins.superReference, scope, parentNode);
   }
   else compiler->declareClassParent(parentRef, scope, parentNode);
}

void Compiler::Class :: declareClassClass(ClassScope& classClassScope, SyntaxNode node, ref_t parentRef)
{
   classClassScope.info.header.flags |= elClassClass; // !! IMPORTANT : classclass flags should be set

   compiler->declareClassParent(classClassScope.moduleScope->buildins.superReference, classClassScope, node);

   // inherit sealed static methods
   auto parentClass = mapClassSymbol(classClassScope, parentRef);
   ClassInfo parentInfo;
   if (compiler->_logic->defineClassInfo(*classClassScope.moduleScope, parentInfo, parentClass.typeInfo.typeRef)) {
      for (auto it = parentInfo.attributes.start(); !it.eof(); ++it) {
         auto key = it.key();

         if (key.value2 == ClassAttribute::SealedStatic) {
            classClassScope.info.attributes.add(key, *it);

            auto methodInfo = parentInfo.methods.get(key.value1);
            methodInfo.inherited = true;
            classClassScope.info.methods.add(key.value1, methodInfo);
         }
      }
   }

   compiler->generateClassDeclaration(classClassScope, node, 0);
   compiler->inheritStaticMethods(classClassScope, node);

   // declare in-place constructor if required
   if (test(scope.info.header.flags, elStructureRole) && !test(scope.info.header.flags, elDynamicRole)) {
      compiler->injectInplaceConstructors(classClassScope, scope, node);
   }

   // save declaration
   classClassScope.save();
}

void Compiler::Class::load()
{
   scope.moduleScope->loadClassInfo(scope.info, scope.reference, false);
   scope.abstractMode = test(scope.info.header.flags, elAbstract);
   if (test(scope.info.header.flags, elExtension))
      scope.extensionClassRef = scope.getAttribute(ClassAttribute::ExtensionRef);

   // check if the class have private fields
   for (auto it = scope.info.fields.start(); !it.eof(); ++it) {
      if (FieldInfo::checkHint(*it, FieldHint::Private)) {
         IdentifierString postfix("$");
         postfix.appendInt(scope.info.inheritLevel);
         if (it.key().endsWith(*postfix)) {
            scope.withPrivateField = true;
            break;
         }
      }
   }
}

// --- Compiler::ClassClass ---

Compiler::ClassClass::ClassClass(Class& classHelper)
   : CommonHelper(classHelper.compiler),
   scope(classHelper.scope.parent, classHelper.scope.info.header.classRef, classHelper.scope.visibility,
      &classHelper.scope.info, classHelper.scope.reference, classHelper.scope.withDebugInfo)
{
}

void Compiler::ClassClass::load()
{
   scope.moduleScope->loadClassInfo(scope.info, scope.reference, false);
}

// --- Compiler::Method ---

Compiler::Method::Method(Class& cls)
   : CommonHelper(cls.compiler), scope(&cls.scope)
{
}

Compiler::Method::Method(Compiler* compiler, ClassScope& classScope)
   : CommonHelper(compiler), scope(&classScope)
{
}

bool Compiler::Method :: isMethodInvoker(SyntaxNode current)
{
   if (scope.info.byRefHandler && !scope.checkHint(MethodHint::InterfaceDispatcher)) {
      return true;
   }
   else if (test(current.arg.reference, FUNCTION_MESSAGE) && current.existChild(SyntaxKey::AsyncInvoker)) {
      return true;
   }

   return false;
}

void Compiler::Method::compile(BuildTreeWriter& writer, SyntaxNode current)
{
   ClassScope* classScope = Scope::getScope<ClassScope>(scope, Scope::ScopeLevel::Class);

   compiler->initializeMethod(*classScope, scope, current);

#ifdef FULL_OUTOUT_INFO
   IdentifierString messageName;
   ByteCodeUtil::resolveMessageName(messageName, scope.module, scope.message);

   compiler->_errorProcessor->info(infoCurrentMethod, *messageName);
#endif // FULL_OUTOUT_INFO

   bool invalid = false;

   // if it is a dispatch handler
   if (scope.message == scope.moduleScope->buildins.dispatch_message) {
      invalid |= test(scope.info.extra_hints, (ref_t)MethodExtraHint::HasInlineExpr);

      compiler->compileDispatcherMethod(writer, scope, current,
         test(classScope->info.header.flags, elWithGenerics),
         test(classScope->info.header.flags, elWithVariadics));
   }
   // if it is a dispatch & cast handler
   else if (scope.message == scope.moduleScope->buildins.cast_dispatch_message) {
      invalid |= test(scope.info.extra_hints, (ref_t)MethodExtraHint::HasInlineExpr);

      compiler->compileDispatchAndCastMethod(writer, scope, current);
   }
   // if it is an abstract one
   else if (scope.checkHint(MethodHint::Abstract)) {
      compiler->compileAbstractMethod(writer, scope, current, classScope->abstractMode);
   }
   // if it is an initializer
   else if (scope.checkHint(MethodHint::Initializer)) {
      invalid |= test(scope.info.extra_hints, (ref_t)MethodExtraHint::HasInlineExpr);

      compiler->compileInitializerMethod(writer, scope, current.parentNode());
   }
   else if (scope.checkHint(MethodHint::Yieldable)) {
      invalid |= test(scope.info.extra_hints, (ref_t)MethodExtraHint::HasInlineExpr);

      compiler->compileYieldMethod(writer, scope, current, classScope->withDebugInfo);
   }
   else if (scope.checkHint(MethodHint::Async)) {
      invalid |= test(scope.info.extra_hints, (ref_t)MethodExtraHint::HasInlineExpr);

      compiler->compileAsyncMethod(writer, scope, current, classScope->withDebugInfo);
   }
   else if (isMethodInvoker(current)) {
      invalid |= test(scope.info.extra_hints, (ref_t)MethodExtraHint::HasInlineExpr);

      compiler->compileMethodInvoker(writer, scope, current, classScope->withDebugInfo);
   }
   // if it is a normal method
   else compiler->compileMethod(writer, scope, current, classScope->withDebugInfo);

   if (invalid) {
      scope.raiseError(errIllegalMethod, current);
   }
}

void Compiler::Method::compileConstructor(BuildTreeWriter& writer, SyntaxNode current, ClassScope& classClassScope)
{
   ClassScope* classScope = Scope::getScope<ClassScope>(scope, Scope::ScopeLevel::Class);

   compiler->initializeMethod(classClassScope, scope, current);
   scope.constructorMode = true;

#ifdef FULL_OUTOUT_INFO
   IdentifierString messageName;
   ByteCodeUtil::resolveMessageName(messageName, scope.module, scope.message);

   compiler->_errorProcessor->info(infoCurrentMethod, *messageName);
#endif // FULL_OUTOUT_INFO

   compiler->compileConstructor(writer, scope, classClassScope, current, classScope->isAbstract());
}

void Compiler::Method::compileConstructor(BuildTreeWriter& writer, SyntaxNode current, ClassClass& classClassHelper)
{
   compileConstructor(writer, current, classClassHelper.scope);
}

// --- Compiler::Code ---

Compiler::Code::Code(Method& method)
   : CommonHelper(method.compiler), scope(&method.scope)
{
}

// --- Compiler::Expression ---

Compiler::Expression::Expression(Compiler* compiler, CodeScope& codeScope, BuildTreeWriter& writer, bool debugInfo, ArgumentsInfo* updatedOuterArgs)
   : CommonHelper(compiler), scope(&codeScope), writer(&writer), branchVerification(nullptr), updatedOuterArgs(updatedOuterArgs)
{
   withDebugInfo = debugInfo;
}

Compiler::Expression::Expression(Compiler* compiler, SourceScope& symbolScope, BuildTreeWriter& writer)
   : CommonHelper(compiler), scope(&symbolScope), writer(&writer), branchVerification(nullptr), updatedOuterArgs(nullptr)
{
   withDebugInfo = symbolScope.withDebugInfo;
}

Compiler::Expression::Expression(Symbol& symbol, BuildTreeWriter& writer)
   : CommonHelper(symbol.compiler), scope(&symbol.scope), writer(&writer), branchVerification(nullptr), updatedOuterArgs(nullptr)
{
   withDebugInfo = symbol.scope.withDebugInfo;
}

Compiler::Expression::Expression(Code& code, BuildTreeWriter& writer, bool debugInfo)
   : CommonHelper(code.compiler), scope(&code.scope), writer(&writer), branchVerification(nullptr), updatedOuterArgs(nullptr)
{
   withDebugInfo = debugInfo;
}

ref_t Compiler::Expression :: resolveStrongType(TypeInfo typeInfo, bool declarationMode)
{
   return compiler->resolveStrongType(scope, typeInfo, declarationMode);
}

ObjectInfo Compiler::Expression::compileSymbolRoot(SyntaxNode bodyNode, ExpressionAttribute mode, ref_t targetRef)
{
   writer->appendNode(BuildKey::OpenStatement);
   addBreakpoint(*writer, findObjectNode(bodyNode), BuildKey::Breakpoint);

   ObjectInfo retVal = compile(bodyNode.firstChild(), targetRef, mode);

   writeObjectInfo(boxArgument(retVal, false, true, false));

   writer->appendNode(BuildKey::EndStatement);

   writer->appendNode(BuildKey::VirtualBreakpoint);

   scope.syncStack();

   return retVal;
}

static inline int countClosures(SyntaxNode node)
{
   SyntaxNode current = node.firstChild();
   int counter = 0;
   while (current != SyntaxKey::None) {
      switch (current.key) {
         case SyntaxKey::Expression:
         case SyntaxKey::Object:
         case SyntaxKey::MessageOperation:
         case SyntaxKey::PropertyOperation:
            counter += countClosures(current);
            break;
         case SyntaxKey::NestedBlock:
         case SyntaxKey::ClosureBlock:
         case SyntaxKey::LazyOperation:
            counter++;
            break;
         default:
            break;
      }

      current = current.nextNode();
   }

   return counter;
}

static inline bool isClosureConflictExpected(SyntaxNode node)
{
   SyntaxNode current = node == SyntaxKey::Expression ? node.firstChild() : node;
   switch (current.key) {
      case SyntaxKey::MessageOperation:
      case SyntaxKey::PropertyOperation:
         return countClosures(current) > 1;
      default:
         return false;
   }
}

ObjectInfo Compiler::Expression :: compileRoot(SyntaxNode node, ExpressionAttribute mode)
{
   SyntaxNode current = node.firstChild();
   if (current == SyntaxKey::CodeBlock) {
      // HOTFIX : if it is an codeblock inside an expression - no need for open / end statements
      return compileSubCode(current, mode, true);
   }

   bool noDebugInfo = EAttrs::test(mode, EAttr::NoDebugInfo);
   if (!noDebugInfo) {
      writer->appendNode(BuildKey::OpenStatement);
      Compiler::addBreakpoint(*writer, findObjectNode(node), BuildKey::Breakpoint);
   }

   if (isClosureConflictExpected(node)) {
      scope.trackingClosureLocals = true;

      mode = mode | EAttr::LookaheadExprMode;
   }

   auto retVal = compile(node, 0, mode);

   //if (isBoxingRequired(retVal)) {
   //   retVal = boxArgumentInPlace(writer, scope, retVal);
   //}

   if (!noDebugInfo)
      writer->appendNode(BuildKey::EndStatement);

   scope.syncStack();

   return retVal;
}

ObjectInfo Compiler::Expression :: handleReturning(SyntaxNode node, ObjectInfo retVal, ExpressionAttribute mode, bool byRefHandler,
   bool nillableOutput, TypeInfo outputInfo)
{
   bool dynamicRequired = EAttrs::testAndExclude(mode, EAttr::DynamicObject);

   if (byRefHandler) {
      CodeScope* codeScope = Scope::getScope<CodeScope>(scope, Scope::ScopeLevel::Code);
      assert(codeScope != nullptr);

      ObjectInfo byRefTarget = codeScope->mapByRefReturnArg();

      bool nillableOp = false;
      if (!compileAssigningOp(byRefTarget, retVal, nillableOp))
         scope.raiseError(errInvalidOperation, node);

      if (nillableOp)
         handleNillableReturn(node, retVal);

      retVal = scope.mapSelf();
   }
   // NOTE : if the operation will not return control normally no need to typecast the operation
   else if (retVal.mode != TargetMode::ThrowOp) {
      // HOTFIX : converting nil value to a structure is not allowed in returning expression
      if (retVal.kind == ObjectKind::Nil && compiler->_logic->isEmbeddableStruct(*scope.moduleScope, outputInfo)) {
         scope.raiseError(errInvalidOperation, node);
      }

      if (retVal.kind == ObjectKind::TempLocal)
         unboxRetVal(retVal);

      retVal = boxArgument(retVal,
         !dynamicRequired && retVal.kind == ObjectKind::SelfBoxableLocal, true, false);

      if (retVal.typeInfo.nillable && !nillableOutput) {
         handleNillableReturn(node, retVal);
      }

      if (!hasToBePresaved(retVal)) {
         writeObjectInfo(retVal);
      }
      else if (retVal.kind == ObjectKind::Symbol) {
         writeObjectInfo(retVal);

         retVal = { ObjectKind::Object, retVal.typeInfo, 0 };
      }

      outputInfo = compiler->resolveStrongTypeInfo(scope, retVal.typeInfo);

      compiler->_logic->validateAutoType(*scope.moduleScope, outputInfo);

      scope.resolveAutoOutput(outputInfo);
   }

   return retVal;
}

ObjectInfo Compiler::Expression :: compileReturning(SyntaxNode node, ExpressionAttribute mode, TypeInfo outputInfo)
{
   CodeScope* codeScope = Scope::getScope<CodeScope>(scope, Scope::ScopeLevel::Code);
   if (codeScope == nullptr) {
      scope.raiseError(errInvalidOperation, node);

      return {};
   }

   if (withDebugInfo) {
      writer->appendNode(BuildKey::OpenStatement);
      addBreakpoint(*writer, findObjectNode(node), BuildKey::Breakpoint);
   }

   ObjectInfo retVal = {};
   SyntaxNode exprNode = node.findChild(SyntaxKey::Expression, SyntaxKey::CodeBlock);
   switch (exprNode.key) {
      case SyntaxKey::Expression:
         if (outputInfo.nillable)
            mode = mode | EAttr::Nillable;

         retVal = compile(node.findChild(SyntaxKey::Expression), outputInfo.typeRef,
            mode | EAttr::Root | EAttr::RetValExpected);
         break;
      case SyntaxKey::CodeBlock:
         retVal = compiler->compileCode(*writer, *codeScope, exprNode, true);
         break;
      default:
         assert(false);
         break;
   }

   retVal = handleReturning(node, retVal, mode, codeScope->isByRefHandler(),
      codeScope->isNillableOutput(), outputInfo);

   if (withDebugInfo) {
      writer->appendNode(BuildKey::EndStatement);
      writer->appendNode(BuildKey::VirtualBreakpoint);
   }

   writer->appendNode(BuildKey::goingToEOP);

   scope.syncStack();

   return retVal;
}

ObjectInfo Compiler::Expression :: compile(SyntaxNode node, TypeInfo targetType, ExpressionAttribute mode)
{
   bool paramMode = EAttrs::testAndExclude(mode, EAttr::Parameter);
   bool noPrimitives = EAttrs::testAndExclude(mode, EAttr::NoPrimitives);
   bool dynamicRequired = EAttrs::testAndExclude(mode, EAttr::DynamicObject);
   bool lookaheadMode = EAttrs::testAndExclude(mode, EAttr::LookaheadExprMode) && compiler->_lookaheadOptMode;
   bool nillableArg = EAttrs::test(mode, EAttr::Nillable);

   ObjectInfo retVal;

   SyntaxNode current = node == SyntaxKey::Expression ? node.firstChild() : node;
   switch (current.key) {
      case SyntaxKey::MessageOperation:
         if (lookaheadMode) {
            retVal = compileLookAhead(current, targetType, mode);
         }
         else retVal = compileMessageOperation(current, targetType, mode);
         break;
      case SyntaxKey::NewOperation:
         retVal = compileNewOperation(current.firstChild(), targetType);
         break;
      case SyntaxKey::NewArrayOperation:
         retVal = compileNewArrayOperation(current, targetType, mode);
         break;
      case SyntaxKey::PropertyOperation:
         if (lookaheadMode) {
            retVal = compileLookAhead(current, targetType, mode);
         }
         else retVal = compilePropertyOperation(current, targetType, mode);
         break;
      case SyntaxKey::NilMessageOperation:
         retVal = compileNillableMessageOperation(current, targetType, mode);
         break;
      case SyntaxKey::NotNilMessageOperation:
         retVal = compileNotNilMessageOperation(current, targetType, mode);
         break;
      case SyntaxKey::AltMessageOperation:
         retVal = compileAltMessageOperation(current/*, targetRef, mode*/);
         break;
      case SyntaxKey::AssignOperation:
      case SyntaxKey::AddOperation:
      case SyntaxKey::SubOperation:
      case SyntaxKey::MulOperation:
      case SyntaxKey::DivOperation:
      case SyntaxKey::LenOperation:
      case SyntaxKey::LessOperation:
      case SyntaxKey::GreaterOperation:
      case SyntaxKey::NameOperation:
      case SyntaxKey::EqualOperation:
      case SyntaxKey::NotOperation:
      case SyntaxKey::NotEqualOperation:
      case SyntaxKey::NotLessOperation:
      case SyntaxKey::NotGreaterOperation:
      case SyntaxKey::NestedExpression:
      case SyntaxKey::BAndOperation:
      case SyntaxKey::BOrOperation:
      case SyntaxKey::BXorOperation:
      case SyntaxKey::BNotOperation:
      case SyntaxKey::ShlOperation:
      case SyntaxKey::ShrOperation:
      case SyntaxKey::NegateOperation:
      case SyntaxKey::XorOperation:
         retVal = compileOperation(current, (int)current.key - OPERATOR_MAKS, targetType, mode);
         break;
      case SyntaxKey::ValueOperation:
         retVal = compileValueOperation(current, (int)current.key - OPERATOR_MAKS, targetType, mode);
         break;
      case SyntaxKey::ExprValOperation:
      case SyntaxKey::SizeOperation:
         retVal = compileEvalOnlySpecialOperation(current);
         break;
      case SyntaxKey::IsOperation:
         retVal = compileIsOperation(current);
         break;
      case SyntaxKey::BreakOperation:
      case SyntaxKey::ContinueOperation:
         retVal = compileSpecialOperation(/*current, */(int)current.key - OPERATOR_MAKS/*, targetRef*/);
         break;
      case SyntaxKey::AsyncOperation:
         retVal = compileAsyncOperation(current, /*targetRef*/0, paramMode || EAttrs::test(mode, EAttr::RetValExpected), dynamicRequired, false);
         //targetRef = 0;
         break;
      case SyntaxKey::YieldOperation:
         compileYieldOperation(current);
         break;
      case SyntaxKey::AddAssignOperation:
      case SyntaxKey::SubAssignOperation:
      case SyntaxKey::MulAssignOperation:
      case SyntaxKey::DivAssignOperation:
      case SyntaxKey::IncOperation:
      case SyntaxKey::DecOperation:
         retVal = compileAssignOperation(current, (int)current.key - OPERATOR_MAKS, targetType.typeRef);
         break;
      case SyntaxKey::AndOperation:
      case SyntaxKey::OrOperation:
         retVal = compileBoolOperation(current, (int)current.key - OPERATOR_MAKS);
         if (targetType.typeRef)
            typecastObject(current, retVal, targetType.typeRef, EAttrs::test(mode, EAttr::Nillable));

         break;
      case SyntaxKey::IndexerOperation:
         retVal = compileIndexerOperation(current, (int)current.key - OPERATOR_MAKS, targetType.typeRef);
         break;
      case SyntaxKey::IfOperation:
      case SyntaxKey::IfNotOperation:
      case SyntaxKey::IfElseOperation:
         retVal = compileBranchingOperation(current, (int)current.key - OPERATOR_MAKS,
            EAttrs::test(mode, EAttr::RetValExpected), EAttrs::test(mode, EAttr::NoDebugInfo));
         break;
      case SyntaxKey::BranchOperation:
         // HOTFIX : used for script based code
         retVal = compileBranchingOperation(current,
            (current.firstChild().nextNode().nextNode() != SyntaxKey::None ? IF_ELSE_OPERATOR_ID : IF_OPERATOR_ID),
            EAttrs::test(mode, EAttr::RetValExpected), false);
         break;
      case SyntaxKey::LoopOperation:
         retVal = compileLoop(current.firstChild(), mode);
         break;
      case SyntaxKey::ExternOperation:
         retVal = compileExtern(current.firstChild(), mode);
         break;
      case SyntaxKey::CatchOperation:
         retVal = compileCatchOperation(current);
         break;
      case SyntaxKey::FinalOperation:
         retVal = compileFinalOperation(current, mode);
         break;
      case SyntaxKey::AltOperation:
         retVal = compileAltOperation(current);
         break;
      case SyntaxKey::IsNilOperation:
         retVal = compileIsNilOperation(current);
         break;
      case SyntaxKey::ReturnExpression:
         retVal = compile(current.firstChild(), 0, mode);
         break;
      case SyntaxKey::Expression:
         retVal = compile(current, targetType, mode);
         targetType = {};
         break;
      case SyntaxKey::Object:
         retVal = compileObject(current, mode);
         break;
      case SyntaxKey::NestedBlock:
         retVal = compileNested(current, mode);
         break;
      case SyntaxKey::ClosureBlock:
         retVal = compileClosure(current, targetType.typeRef, mode);
         break;
      case SyntaxKey::LazyOperation:
         retVal = compileClosure(current, 0, mode);
         break;
      case SyntaxKey::CodeBlock:
         retVal = compileSubCode(current, mode, true);
         break;
      case SyntaxKey::CollectionExpression:
         retVal = compileCollection(current, mode, targetType.typeRef);
         break;
      case SyntaxKey::KeyValueExpression:
         retVal = compileKeyValue(current/*, mode*/);
         break;
      case SyntaxKey::Type:
      case SyntaxKey::ReferOperation:
      case SyntaxKey::MetaPropOperation:
         scope.raiseError(errInvalidOperation, node);
         break;
      case SyntaxKey::Attribute:
      {
         EAttrs exprAttr = mode;
         if (!compiler->_logic->validateExpressionAttribute(current.arg.reference, exprAttr))
            scope.raiseError(errInvalidHint, current);;

         return compile(current.nextNode(), targetType, exprAttr.attrs);
         break;
      }
      case SyntaxKey::TupleCollection:
         retVal = compileTupleCollection(current, targetType.typeRef);
         break;
      case SyntaxKey::TupleAssignOperation:
         retVal = compileTupleAssigning(current);
         break;
      case SyntaxKey::ClosureOperation:
         if (isLocalVariable(current.firstChild())) {
            retVal = compileAddressOperation(current.firstChild(), targetType.typeRef);
         }
         else retVal = compileClosureOperation(current, targetType.typeRef);
         break;
      case SyntaxKey::Interpolation:
         retVal = compileInterpolation(current);
         break;
      case SyntaxKey::SwitchOperation:
         compileSwitchOperation(current, 0, false, EAttrs::test(mode, EAttr::NoDebugInfo));
         break;
      case SyntaxKey::SwitchExpression:
         retVal = compileSwitchOperation(current, targetType.typeRef, true, EAttrs::test(mode, EAttr::NoDebugInfo));
         break;
      case SyntaxKey::None:
      case SyntaxKey::Message:
         assert(false);
         break;
      case SyntaxKey::SpreadOperation:
         scope.raiseError(errInvalidOperation, current);
         break;
      default:
         retVal = compileObject(node, mode);
         break;
   }

   retVal = validateObject(node, retVal, targetType.typeRef,
      noPrimitives, paramMode, dynamicRequired, nillableArg);

   return retVal;
}

ObjectInfo Compiler::Expression::compileInterpolation(SyntaxNode node)
{
   ArgumentsInfo arguments;
   SyntaxNode current = node.firstChild();
   while (current != SyntaxKey::None) {
      ObjectInfo arg = {};
      if (current == SyntaxKey::interpolate) {
         arg = compiler->mapTerminal(scope, current, {}, EAttr::None);
      }
      else arg = compile(current, 0, EAttr::None);

      arguments.add(arg);

      current = current.nextNode();
   }

   ref_t typeRef = scope.moduleScope->buildins.superReference;
   ref_t signRef = scope.module->mapSignature(&typeRef, 1, false);
   mssg_t conversionMssg = encodeMessage(scope.module->mapAction("$#constructor", signRef, false), 1, FUNCTION_MESSAGE | VARIADIC_MESSAGE);

   ObjectInfo source = {};
   mssg_t messageRef = 0;
   NamespaceScope* nsScope = Scope::getScope<NamespaceScope>(scope, Scope::ScopeLevel::Namespace);
   auto constInfo = nsScope->extensions.get(conversionMssg);
   if (constInfo.value1) {
      messageRef = constInfo.value2;
      source = compiler->mapClassSymbol(scope, constInfo.value1);
   }
   else scope.raiseError(errInvalidOperation, node);

   MessageCallOp callOp(this, node, source, false, false);
   callOp.initOp(messageRef, EAttr::NoExtension);
   return callOp.compile(messageRef, arguments, EAttr::StrongResolved | EAttr::NoExtension);
}

ObjectInfo Compiler::Expression :: compileObject(SyntaxNode node, ExpressionAttribute mode)
{
   if (node == SyntaxKey::Object) {
      ObjectInfo retVal = compiler->mapObject(scope, node, mode);
      switch (retVal.kind) {
         case ObjectKind::ConstantLiteral:
         {
            ArgumentsInfo arguments;
            ref_t typeRef = scope.moduleScope->buildins.literalReference;
            ref_t signRef = scope.module->mapSignature(&typeRef, 1, false);

            return compileNewOp(node, retVal, signRef, arguments);
         }
         case ObjectKind::Unknown:
            if (isDirectMethodCall(node, true)) {
               // if direct method call is possible (without specifying target)
               ArgumentsInfo arguments;
               ObjectInfo source = scope.mapSelf(true);

               retVal = compileMessageOperationR(node, node, source, arguments,
                  0, true, false, false, mode);
            }
            else scope.raiseError(errUnknownObject, node.lastChild(SyntaxKey::TerminalMask));
            break;
         default:
            break;
      }

      return retVal;
   }
   else return compile(node, 0, mode);
}

void Compiler::Expression :: prepareConflictResolution()
{
   scope.trackingClosureLocals = false;

   for (auto it = scope.trackingLocals.start(); !it.eof(); ++it) {
      if ((*it).mode == TrackingMode::Updated) {
         ObjectInfo local = { it.key().value1, (*it).typeInfo, it.key().value2 };

         if (local.kind == ObjectKind::LocalAddress) {
            local = boxArgument(local, false, true, false);
            local.mode = TargetMode::LocalAddressUnboxingRequired;

            scope.tempLocals.add(it.key(), local);
         }
         else scope.tempLocals.add(it.key(), boxRefArgumentInPlace(local));
      }
   }
}

ObjectInfo Compiler::Expression :: compileLookAhead(SyntaxNode node, TypeInfo targetType, ExpressionAttribute mode)
{
   BuildNode lastNode = writer->CurrentNode().lastChild();

   ObjectInfo retVal;

   switch (node.key) {
      case SyntaxKey::MessageOperation:
         retVal = compileMessageOperation(node, targetType, mode);
         break;
      case SyntaxKey::PropertyOperation:
         retVal = compilePropertyOperation(node, targetType, mode);
         break;
      default:
         assert(false);
         break;
   }

   bool overrideTarget = !targetType.typeRef && compiler->_logic->isEmbeddable(*scope.moduleScope, retVal.typeInfo.typeRef);
   if (overrideTarget || scope.unboxingConflictFound) {
      if (overrideTarget)
         targetType = retVal.typeInfo;

      // bad luck, we must rollback the changes and compile again
      if (updatedOuterArgs)
         updatedOuterArgs->clear();

      scope.tempLocals.clear();

      lastNode = lastNode.nextNode();
      while (lastNode != BuildKey::None) {
         lastNode.setKey(BuildKey::Idle);

         lastNode = lastNode.nextNode();
      }

      if (scope.unboxingConflictFound) {
         prepareConflictResolution();
      }

      switch (node.key) {
         case SyntaxKey::MessageOperation:
            retVal = compileMessageOperation(node, targetType, mode);
            break;
         case SyntaxKey::PropertyOperation:
            retVal = compilePropertyOperation(node, targetType, mode);
            break;
         default:
            assert(false);
            break;
      }
   }

   return retVal;
}

bool Compiler::Expression :: checkValidity(ObjectInfo target, MessageResolution& resolution, bool allowPrivateCall)
{
   ref_t targetRef = resolution.extensionRef ? resolution.extensionRef : compiler->resolveStrongType(scope, target.typeInfo);

   CheckMethodResult result = {};
   if (MessagingLogic::checkMethod(*scope.moduleScope, targetRef, resolution.message, result)) {
      return checkValidity(target, result, allowPrivateCall);
   }

   return false;
}

bool Compiler::Expression :: checkValidity(ObjectInfo target, CheckMethodResult& result, bool allowPrivateCall)
{
   switch (result.visibility) {
      case Visibility::Private:
         if (allowPrivateCall || isSelfCall(target) || isClassClassOperation(scope, target)) {
            return true;
         }
         break;
      case Visibility::Protected:
         if (isSelfCall(target) || target.kind == ObjectKind::SuperLocal) {
            return true;
         }
         break;
      case Visibility::Internal:
         if (compiler->_logic->isInternalOp(*scope.moduleScope, compiler->resolveStrongType(scope, target.typeInfo))) {
            return true;
         }
         if (test(scope.getClassFlags(), elTemplatebased)
            && compiler->_logic->isTemplateInternalOp(*scope.moduleScope, scope.getClassRef(),
                  compiler->resolveStrongType(scope, target.typeInfo)))
         {
            return true;
         }
         break;
      case Visibility::Public:
         return true;
      default:
         break;
   }

   return false;
}

bool Compiler::Expression :: resolveAndValidate(ObjectInfo target, ref_t targetRef, mssg_t message,
   CheckMethodResult& result, bool weakCall, bool allowPrivateCall)
{
   if (weakCall
      ? false : MessagingLogic::resolveCallType(*scope.moduleScope, targetRef, message, result))
   {
      return checkValidity(target, result, allowPrivateCall);
   }

   return false;
}

void Compiler::Expression :: unboxAutoRangeCollection(SyntaxNode& spreadNode, SyntaxNode& tupleNode, ObjectInfo source,
   ref_t actionRef, bool functionMode)
{
   pos_t threshold = (functionMode || source.kind == ObjectKind::Extension) ? 1 : 2;
   pos_t counter = 0;

   // try to find the weak message with the biggest list of arguments
   for (pos_t argCount = ARG_COUNT; argCount > 0; argCount--) {
      mssg_t weakMessage = encodeMessage(actionRef, argCount, 0);

      CheckMethodResult dummy = {};
      if (MessagingLogic::checkMethod(*scope.moduleScope, compiler->retrieveType(scope, source), weakMessage, dummy)) {
         counter = argCount;
         break;
      }
   }

   if (counter < threshold)
      scope.raiseError(errInvalidOperation, spreadNode);

   spreadNode.setKey(SyntaxKey::Expression);
   tupleNode.setKey(SyntaxKey::Expression);

   SyntaxNode exprNode = tupleNode.firstChild();

   SyntaxTreeWriter tempWriter(spreadNode);
   tempWriter.setBookmark(spreadNode);
   while (counter > threshold) {
      tempWriter.inject(SyntaxKey::Expression);
      SyntaxTree::copyNodeSafe(tempWriter, exprNode, true);

      counter--;
   }
}

static inline void unboxTupleCollection(SyntaxNode& spreadNode, SyntaxNode& tupleNode)
{
   // NOTE unboxing tuple collection as a normal argument list
   SyntaxTreeWriter writer(spreadNode);
   writer.setBookmark(spreadNode);

   SyntaxNode exprNode = tupleNode.firstChild();

   SyntaxNode current = exprNode.nextNode();
   while (current != SyntaxKey::None) {
      writer.inject(SyntaxKey::Expression);
      SyntaxTree::copyNodeSafe(writer, current);
      current.setKey(SyntaxKey::Idle);

      current = current.nextNode();
   }

   spreadNode.setKey(SyntaxKey::Expression);
   tupleNode.setKey(SyntaxKey::Expression);
}

void Compiler::Expression :: resolveSpeadOperationArgAtCompiletime(SyntaxNode current, ObjectInfo source)
{
   IdentifierString messageStr;
   parseMessageAndGoToArguments(current, messageStr);

   bool functionMode = false;
   while (current != SyntaxKey::None) {
      if (current == SyntaxKey::SpreadOperation) {
         SyntaxNode expr = current.firstChild(SyntaxKey::ScopeMask);
         while (expr == SyntaxKey::Expression)
            expr = expr.firstChild();

         switch (expr.key) {
            case SyntaxKey::TupleCollection:
               // spread the tuple in compile-time
               unboxTupleCollection(current, expr);
               break;
            case SyntaxKey::AutoRangeCollection:
               if (messageStr.empty()) {
                  functionMode = true;
                  messageStr.copy(INVOKE_MESSAGE);
               }

               // spread the auto range in compile-time
               unboxAutoRangeCollection(current, expr, source, 
                  scope.module->mapAction(*messageStr, 0, false),
                  functionMode);
               break;
            default:
               break;
         }
      }

      current = current.nextNode(SyntaxKey::ScopeMask);
   }
}

inline void Compiler::Expression :: loadMessagingScope(ObjectInfo source, bool ignoreVariadics, MessagingScope& callScope)
{
   callScope.targetRef = compiler->resolveStrongType(scope, source.typeInfo);
   callScope.weakOp = source.mode == TargetMode::Weak;
   callScope.isSelfCall = isSelfCall(source);
   callScope.isSuperCall = source.kind == ObjectKind::SuperLocal;
   callScope.isClassClassOperation = isClassClassOperation(scope, source);
   callScope.ignoreVariadics = ignoreVariadics;
}

ObjectInfo Compiler::Expression :: compileMessageOperationR(SyntaxNode node, SyntaxNode messageNode, ObjectInfo source, ArgumentsInfo& arguments,
   TypeInfo expectedType, bool propertyMode, bool probeMode, bool ignoreVariadics, ExpressionAttribute attrs)
{
   ObjectInfo retVal = {};

   if (!propertyMode && isWithSpreadOperation(messageNode)) {
      resolveSpeadOperationArgAtCompiletime(messageNode, source);
      // HOTFIX: refresh key, it may be changed
      messageNode.refresh();
   }

   MessageCallOp callOp(this, node, source, ignoreVariadics,
      EAttrs::testAndExclude(attrs, EAttr::AsyncOp));
   callOp.initOp(compiler->mapMessage(scope, messageNode, propertyMode,
      source.kind == ObjectKind::Extension, probeMode), attrs);

   if (propertyMode || !callOp.isFunctionMessage())
      arguments.add(source);

   if (messageNode.nextNode() == SyntaxKey::TemplateArg) {
      messageNode = messageNode.nextNode();

      // NOTE : initTemplateArgs goes through the templare arguments
      callOp.initTemplateArgs(messageNode);
   }
   
   EAttr paramMode = EAttr::NoPrimitives;
   ref_t expectedSignRef = 0;
   int resolvedNillableArgs = 0;
   mssg_t resolvedMessage = callOp.resolveMessageAtCompileTime(expectedSignRef, resolvedNillableArgs, paramMode);

   ArgumentListType argListType = ArgumentListType::Normal;
   callOp.setImplicitSignature(
      compileMessageArguments(messageNode, arguments, expectedSignRef, paramMode, argListType, resolvedNillableArgs));

   if (!resolvedMessage && source.kind == ObjectKind::PropertyNameLiteral && callOp.isFunctionCall(1)) {
      // HOTFIX : recognize a property call and replace it with a direct operation
      callOp.overrideOp(encodeMessage(source.reference, 1, PROPERTY_MESSAGE), arguments[0]);
   }

   EAttr opMode = EAttrs::testAndExclude(attrs, EAttr::StackUnsafe) ? EAttr::StackUnsafe : EAttr::None;
   if (argListType == ArgumentListType::VariadicArgList || argListType == ArgumentListType::VariadicArgListWithTypecasting) {
      callOp.markAsVariadic();

      opMode = argListType == ArgumentListType::VariadicArgList ? EAttr::WithVariadicArg : EAttr::WithVariadicArgCast;
   }
   else if (argListType == ArgumentListType::SpreadingArgList) {
      callOp.markAsWeak();
      opMode = opMode | EAttr::WithSpreadArg;
   }

   auto byRefResolution = callOp.resolveByRefHandler(expectedType);
   if (byRefResolution.resolved && checkValidity(source, byRefResolution, false)) {
      ObjectInfo tempRetVal = declareTempLocal(expectedType.typeRef, false);

      addOutRetVal(arguments, tempRetVal);
      // adding mark for optimization routine
      if (tempRetVal.kind == ObjectKind::TempLocalAddress)
         writer->appendNode(BuildKey::ByRefOpMark, tempRetVal.argument);

      callOp.compile(byRefResolution, arguments, opMode);

      retVal = tempRetVal;
   }
   else retVal = callOp.compile(callOp.getOpMessageId(), arguments, opMode);

   return retVal;
}

bool Compiler::Expression :: isLocalVariable(SyntaxNode node)
{
   if (isSimpleNode(node)) {
      ObjectInfo obj = compiler->mapObject(scope, node.firstChild(), EAttr::None);

      return obj.kind == ObjectKind::LocalAddress;
   }

   return false;
}

bool Compiler::Expression :: isDirectMethodCall(SyntaxNode& node, bool isProperty)
{
   if (node == SyntaxKey::Message) {
      return true;
   }
   else if (node == SyntaxKey::Object && node.firstChild() == SyntaxKey::identifier) {
      if (isProperty || node.nextNode().compare(SyntaxKey::Expression, SyntaxKey::None)) {
         ustr_t name = node.firstChild().identifier();
         pos_t argCount = SyntaxTree::countSibling(node.nextNode(), SyntaxKey::Expression);

         ClassScope* classScope = Scope::getScope<ClassScope>(scope, Scope::ScopeLevel::OwnerClass);
         if (!classScope)
            return false;

         mssg_t weakMessage = encodeMessage(scope.module->mapAction(name, 0, true), argCount + 1, isProperty ? PROPERTY_MESSAGE : 0);
         if (MessagingLogic::isMessageSupported(classScope->info, weakMessage)) {
            node.setKey(SyntaxKey::Message);
            node.setArgumentReference(weakMessage);

            return true;
         }
         if (test(classScope->info.header.flags, elWithVariadics)) {
            if (MessagingLogic::isMessageSupported(classScope->info,
               encodeMessage(scope.module->mapAction(name, 0, true), 2, VARIADIC_MESSAGE)))
            {
               node.setKey(SyntaxKey::Message);

               return true;
            }
         }
      }
   }
   return false;
}

ObjectInfo Compiler::Expression :: compileAltMessageOperation(SyntaxNode node/*, ref_t expectedRef, ExpressionAttribute attrs*/)
{
   ObjectInfo ehLocal = declareTempStructure({ (int)scope.moduleScope->ehTableEntrySize, false });

   SyntaxNode current = node.firstChild();
   bool propMode = current.key == SyntaxKey::PropertyOperation;
   current = current.firstChild();

   ObjectInfo source = compileObject(current, EAttr::Parameter);
   if (!isSingleObject(source.kind)) {
      bool dummy = false;
      ObjectInfo tempLocal = declareTempLocal(compiler->resolveStrongType(scope, source.typeInfo));
      compileAssigningOp(tempLocal, source, dummy);

      source = tempLocal;
   }

   current = current.nextNode();

   writer->newNode(BuildKey::AltOp, ehLocal.argument);

   writer->newNode(BuildKey::Tape);
   compileMessageOperationR(source, current, propMode);
   writer->closeNode();

   writer->newNode(BuildKey::Tape);
   writeObjectInfo({ ObjectKind::Nil, { V_NIL, 0, true }, 0 });
   writer->closeNode();

   writer->closeNode();

   return { ObjectKind::Object };
}

ObjectInfo Compiler::Expression :: compileNotNilMessageOperation(SyntaxNode node, TypeInfo expectedType, ExpressionAttribute attrs)
{
   CodeScope* codeScope = Scope::getScope<CodeScope>(scope, Scope::ScopeLevel::Code);

   ArgumentsInfo arguments;

   SyntaxNode current = node.firstChild();
   bool propMode = current.key == SyntaxKey::PropertyOperation;
   current = current.firstChild();

   ObjectInfo source = compileObject(current, EAttr::Parameter);
   if (isBoxingRequired(source, false)) {
      // if it is stack-allocated object - the operation is pointless
      scope.raiseWarning(WARNING_LEVEL_1, wrnCannotBeNil, current);
   }

   if (!isSingleObject(source.kind)) {
      bool dummy = false;
      ObjectInfo tempLocal = declareTempLocal(compiler->resolveStrongType(scope, source.typeInfo));
      compileAssigningOp(tempLocal, source, dummy);

      source = tempLocal;
   }

   // mark it as not nil verified 
   codeScope->verifiedObjects.add(source);

   current = current.nextNode();

   ObjectInfo retVal = compileMessageOperationR(node, current, source, arguments,
      expectedType, propMode, false, false, attrs);

   retVal.typeInfo.nillable = false;

   return retVal;
}

ObjectInfo Compiler::Expression :: compileNillableMessageOperation(SyntaxNode node,
   TypeInfo expectedType, ExpressionAttribute attrs)
{
   ObjectInfo retVal = { };

   ArgumentsInfo arguments;

   SyntaxNode current = node.firstChild();
   bool propMode = current.key == SyntaxKey::PropertyOperation;
   current = current.firstChild();

   ObjectInfo source = compileObject(current, EAttr::Parameter);
   if (isBoxingRequired(source, false)) {
      // if it is stack-allocated object - the operation is pointless
      scope.raiseWarning(WARNING_LEVEL_1, wrnCannotBeNil, current);
   }

   if (!isSingleObject(source.kind)) {
      bool dummy = false;
      ObjectInfo tempLocal = declareTempLocal(compiler->resolveStrongType(scope, source.typeInfo));
      compileAssigningOp(tempLocal, source, dummy);

      source = tempLocal;
   }

   // checking if not nil
   ArgumentsInfo condArguments;
   condArguments.add(source);
   condArguments.add({ ObjectKind::Nil, { V_NIL }, 0 });
   ObjectInfo loperand = compileOperation({}, condArguments, NOTEQUAL_OPERATOR_ID, scope.moduleScope->branchingInfo.typeRef);

   writeObjectInfo(loperand);
   writer->appendNode(BuildKey::SavingInStack, 0);

   current = current.nextNode();

   writer->newNode(BuildKey::BranchOp, IF_ELSE_OPERATOR_ID);
   writer->appendNode(BuildKey::Const, scope.moduleScope->branchingInfo.trueRef);

   writer->newNode(BuildKey::Tape);

   CodeScope* parentCodeScope = Scope::getScope<CodeScope>(scope, Scope::ScopeLevel::Code);
   CodeScope codeScope(parentCodeScope);
   codeScope.verifiedObjects.add(source);

   Expression subExpr(compiler, codeScope, *writer, withDebugInfo, updatedOuterArgs);

   retVal = subExpr.compileMessageOperationR(node, current, source, arguments,
      expectedType, propMode, false, false, attrs);   

   retVal.typeInfo.nillable = true;

   writer->closeNode();

   writer->newNode(BuildKey::Tape);
   writeObjectInfo({ ObjectKind::Nil, V_NIL });
   writer->closeNode();

   writer->closeNode();

   return retVal;
}

ObjectInfo Compiler::Expression :: compileNewOperation(SyntaxNode node, TypeInfo targetType)
{
   ObjectInfo retVal = { };

   ArgumentsInfo arguments;
   ArgumentListType argListType = ArgumentListType::Normal;

   SyntaxNode current = node.firstChild();
   ref_t signRef = compileMessageArguments(current, arguments, 0, EAttr::NoPrimitives, argListType, 0);
   if (argListType != ArgumentListType::Normal)
      scope.raiseError(errInvalidOperation, current);

   retVal = compileNewOp(node, Compiler::mapClassSymbol(scope,
      compiler->resolveStrongType(scope, targetType)), signRef, arguments);

   return retVal;
}

ObjectInfo Compiler::Expression :: compileNewArrayOperation(SyntaxNode node, TypeInfo targetType, ExpressionAttribute mode)
{
   bool constOne = EAttrs::testAndExclude(mode, EAttr::ConstantExpr);

   // HOTFIX : if the constant array was already declared, no need to create it again
   if (!constOne || !node.arg.reference) {
      Interpreter interpreter(scope.moduleScope, compiler->_logic);
      ObjectInfo evalRetVal = compiler->evalExpression(interpreter, scope, node.parentNode(), targetType, true);
      if (evalRetVal.kind == ObjectKind::Constant || evalRetVal.kind == ObjectKind::ConstArray)
         return evalRetVal;
   }

   ObjectInfo retVal = { };

   ref_t collectionTypeRef = compiler->resolveStrongType(scope, targetType);
   retVal = compileCollection(node, node.firstChild(), collectionTypeRef, constOne);

   return retVal;
}

ObjectInfo Compiler::Expression :: compileMessageOperation(SyntaxNode node,
   TypeInfo expectedType, ExpressionAttribute attrs)
{
   ObjectInfo retVal = { };
   ObjectInfo source = {};

   ArgumentsInfo arguments;
   ArgumentListType argListType = ArgumentListType::Normal;

   SyntaxNode current = node.firstChild();
   if (isDirectMethodCall(current, false)) {
      // if direct method call is possible (without specifying target)
      source = scope.mapSelf(true);

      return compileMessageOperationR(node, current, source, arguments,
         expectedType, false, false, false, attrs);
   }
   else source = compileObject(current, EAttr::Parameter);

   bool probeMode = source.mode == TargetMode::Probe;
   switch (source.mode) {
      case TargetMode::External:
      {
         compileMessageArguments(current, arguments, 0, EAttr::None, argListType, 0);
         if (argListType != ArgumentListType::Normal)
            scope.raiseError(errInvalidOperation, current);

         retVal = compileExternalOp(current, source, arguments, expectedType);
         break;
      }
      case TargetMode::CreatingArray:
      {
         compileMessageArguments(current, arguments, 0, EAttr::NoPrimitives, argListType, 0);
         if (argListType != ArgumentListType::Normal)
            scope.raiseError(errInvalidOperation, current);

         retVal = compileNewArrayOp(node, source.typeInfo, expectedType.typeRef, arguments);
         break;
      }
      case TargetMode::Creating:
      {
         ref_t signRef = compileMessageArguments(current, arguments, 0, EAttr::NoPrimitives, argListType, 0);
         if (argListType != ArgumentListType::Normal)
            scope.raiseError(errInvalidOperation, current);

         retVal = compileNewOp(node, Compiler::mapClassSymbol(scope,
            compiler->resolveStrongType(scope, source.typeInfo)), signRef, arguments);
         break;
      }
      case TargetMode::Casting:
      {
         retVal = compileMessageOperationR(source, current, false);
         break;
      }
      default:
      {
         // NOTE : the operation target shouldn't be a primtive type
         source = validateObject(node, source, 0, true, true, false, false);

         current = current.nextNode();

         retVal = compileMessageOperationR(node, current, source, arguments,
            expectedType, false, probeMode, false, attrs);

         break;
      }
   }

   return retVal;
}

ObjectInfo Compiler::Expression :: compilePropertyOperation(SyntaxNode node, TypeInfo expectedType, ExpressionAttribute attrs)
{
   ObjectInfo retVal = { };
   ArgumentsInfo arguments;

   SyntaxNode current = node.firstChild();
   ObjectInfo source = compileObject(current, EAttr::Parameter);
   if (invalidObjectMode(source))
      scope.raiseError(errInvalidOperation, node);

   // NOTE : the operation target shouldn't be a primtive type
   source = validateObject(node, source, 0, true, true, false, false);

   current = current.nextNode();

   retVal = compileMessageOperationR(node, current, source, arguments,
      expectedType, true, false, true, attrs);

   return retVal;
}

ObjectInfo Compiler::Expression :: compileSetValueOperation(SyntaxNode lnode, SyntaxNode rnode, int operatorId)
{
   mssg_t message = overwriteArgCount(resolveOperatorMessage(scope.moduleScope, operatorId), 2);

   ObjectInfo loperand = compile(lnode, 0,
      EAttr::Parameter | EAttr::RetValExpected | EAttr::LookaheadExprMode);
   ObjectInfo roperand = compile(rnode, 0, EAttr::Parameter);;

   ref_t roperand_type = compiler->resolveStrongType(scope, roperand.typeInfo);
   ref_t signRef = scope.module->mapSignature(&roperand_type, 1, false);
   ref_t actionRef = scope.module->mapAction(VALUE_MESSAGE, signRef, false);
   message = overwriteAction(message, actionRef);

   CheckMethodResult result = {};
   result.retrieveSetter = compiler->_optMode;
   bool found = MessagingLogic::resolveCallType(*scope.moduleScope, compiler->resolveStrongType(scope,
      loperand.typeInfo), message, result);
   if (found && result.retrieveSetter) {
      ObjectInfo fieldInfo = defineEncapseField(loperand, roperand.typeInfo, result.getterFieldOffset);

      bool dummy = false;
      if (!compileAssigningOp(fieldInfo, roperand, dummy))
         scope.raiseError(errInvalidOperation, lnode.parentNode());

      return {};
   }
   else {
      ArgumentsInfo messageArguments;
      messageArguments.add(loperand);
      messageArguments.add(roperand);

      ref_t arguments[2] = {};
      arguments[0] = compiler->retrieveType(scope, loperand);
      arguments[1] = compiler->retrieveType(scope, roperand);

      return compileWeakOperation(lnode.parentNode(), arguments, 2, loperand,
         messageArguments, message, 0);
   }
}

ObjectInfo Compiler::Expression :: defineEncapseField(ObjectInfo& loperand, TypeInfo outputInfo, int fieldOffset)
{
   if (compiler->_logic->isEmbeddable(*scope.moduleScope, loperand.typeInfo)) {
      TargetMode targetMode = TargetMode::StackAllocated;
      switch (loperand.kind) {
         case ObjectKind::LocalAddress:
         case ObjectKind::TempLocalAddress:
            break;
         case ObjectKind::ReadOnlyFieldAddress:
         case ObjectKind::FieldAddress:
            loperand = boxLocally(loperand, true, true);
            break;
         default:
            loperand = saveToTempLocal(loperand);
            targetMode = TargetMode::None;
            break;
      }

      return { ObjectKind::EncapseFieldAddress, outputInfo, fieldOffset, loperand.argument, targetMode };
   }
   else {
      if (loperand.kind != ObjectKind::Local && loperand.kind != ObjectKind::TempLocal) {
         loperand = saveToTempLocal(loperand);
      }

      return { ObjectKind::EncapseField, outputInfo, fieldOffset, loperand.argument };
   }
}

ObjectInfo Compiler::Expression :: compileValueOperation(SyntaxNode node, int operatorId, TypeInfo targetType, ExpressionAttribute mode)
{
   ObjectInfo loperand = compile(node.firstChild(), 0,
      EAttr::Parameter | EAttr::RetValExpected | EAttr::LookaheadExprMode);

   // validate if direct getter exists for the loperand
   mssg_t message = resolveOperatorMessage(scope.moduleScope, operatorId);
   assert(message != 0);

   CheckMethodResult result = {};
   result.retrieveGetter = compiler->_optMode;
   bool found = EAttrs::test(mode, EAttr::RetValExpected) && MessagingLogic::resolveCallType(*scope.moduleScope, compiler->resolveStrongType(scope,
      loperand.typeInfo), message, result);

   if (found && result.retrieveGetter 
      && compiler->_logic->isCompatible(*scope.moduleScope, targetType, result.outputInfo, CompatibleMode::IgnoreNils)) 
   {
      return defineEncapseField(loperand, result.outputInfo, result.getterFieldOffset);
   }
   else {
      ArgumentsInfo arguments;
      arguments.add(loperand);

      return compileOperation(node, arguments, operatorId, targetType);
   }
}

ObjectInfo Compiler::Expression :: compileOperation(SyntaxNode node, int operatorId, TypeInfo expectedType, ExpressionAttribute mode)
{
   SyntaxNode loperand = node.firstChild();
   SyntaxNode roperand = loperand.nextNode();

   if (operatorId == SET_OPERATOR_ID) {
      // assign operation is a special case
      if (loperand == SyntaxKey::IndexerOperation) {
         return compileOperation(loperand, roperand, SET_INDEXER_OPERATOR_ID, expectedType);
      }
      else if (loperand == SyntaxKey::ValueOperation) {
         return compileSetValueOperation(loperand.firstChild(), roperand, VALUE_OPERATOR_ID);
      }
      else if (loperand == SyntaxKey::Expression) {
         if (!isSimpleNode(loperand))
            scope.raiseError(errInvalidOperation, loperand);

         return compileAssigning(loperand.firstChild(), roperand, mode);
      }
      else return compileAssigning(loperand, roperand, mode);
   }
   else return compileOperation(loperand, roperand, operatorId, expectedType);
}

ObjectInfo Compiler::Expression::compileSpecialOperation(/*SyntaxNode node, */int operatorId/*, ref_t expectedRef*/)
{
   ObjectInfo retVal = {};
   switch (operatorId) {
      case BREAK_OPERATOR_ID:
         writer->appendNode(BuildKey::BreakOp);
         break;
      case CONTINUE_OPERATOR_ID:
         writer->appendNode(BuildKey::ContinueOp);
         break;
      default:
         assert(false);
         break;
   }

   return retVal;
}

ObjectInfo Compiler::Expression :: compileAsyncOperation(SyntaxNode node, ref_t targetRef, bool valueExpected, bool dynamicRequired, bool retMode)
{
   ObjectInfo retVal = {};

   StatemachineClassScope* smScope = Scope::getScope<StatemachineClassScope>(scope, Scope::ScopeLevel::Statemachine);
   if (!smScope) {
      scope.raiseError(errInvalidOperation, node);

      return {}; // !! should never reach it; added to make the compiler happy
   }      

   ObjectInfo contextField = smScope->mapContextField();
   ObjectInfo currentField = smScope->mapCurrentField();

   ObjectInfo exprVal = compile(node.firstChild(), retMode ? targetRef : currentField.typeInfo.typeRef,
      EAttr::AsyncOp | EAttr::StackUnsafe);

   writer->newNode(BuildKey::YieldingOp, -scope.moduleScope->ptrSize);
   writer->newNode(BuildKey::Tape);

   // !! HOTFIX - add the temporal boxed variable whic hrequires unboxing as yield variables (to be resued)
   for (auto it = scope.tempLocals.start(); !it.eof(); ++it) {
      ObjectInfo temp = *it;

      if (isUnboxingRequired(temp.mode)) {
         compiler->markYieldVariable(scope, temp.reference);
      }
   }

   bool nillableOp = false;
   if (!compileAssigningOp(currentField, exprVal, nillableOp))
      scope.raiseError(errInvalidOperation, node);

   if (nillableOp)
      scope.raiseWarning(WARNING_LEVEL_1, wrnReturningNillable, node);

   // saving local variables
   for (auto local_it = smScope->localMappings.start(); !local_it.eof(); ++local_it) {
      bool dummy = false;
      compileAssigningOp({ ObjectKind::Field, (ref_t)*local_it }, { ObjectKind::Local, (ref_t)local_it.key() }, dummy);
   }

   writeObjectInfo(contextField, node);
   writer->appendNode(BuildKey::SavingStackDump);

   writer->appendNode(BuildKey::ExcludeTry); // exclide the current try blocks before exiting an iteration method

   // returning true
   writeObjectInfo({ ObjectKind::Singleton, { scope.moduleScope->branchingInfo.typeRef }, scope.moduleScope->branchingInfo.trueRef });

   writer->appendNode(BuildKey::goingToEOP);

   writer->closeNode();
   writer->closeNode();

   writer->appendNode(BuildKey::IncludeTry); // include the current try blocks again

   if (valueExpected) {
      // to ingnore the compatibility errors, replace Task with Task<T> type, if applicable
      if (compiler->_logic->isCompatible(*scope.moduleScope, currentField.typeInfo, exprVal.typeInfo, CompatibleMode::None))
         currentField.typeInfo = exprVal.typeInfo;

      return retMode ? currentField : convertObject(node, currentField, targetRef, dynamicRequired, false, false, false);
   }
   
   return retVal;
}

void Compiler::Expression :: compileYieldOperation(SyntaxNode node)
{
   MethodScope* methodScope = Scope::getScope<MethodScope>(scope, Scope::ScopeLevel::Method);
   StatemachineClassScope* smScope = Scope::getScope<StatemachineClassScope>(scope, Scope::ScopeLevel::Statemachine);

   if (!methodScope->isYieldable())
      scope.raiseError(errInvalidOperation, node);

   if (scope.checkFlowMode(CodeFlowMode::TryCatch))
      scope.raiseError(errIllegalOperation, node);

   ObjectInfo contextField = smScope->mapContextField();
   ObjectInfo currentField = smScope->mapCurrentField();

   writer->newNode(BuildKey::YieldingOp, -scope.moduleScope->ptrSize);
   writer->newNode(BuildKey::Tape);

   ObjectInfo retVal = compile(node.firstChild(), 0, EAttr::None);

   bool nillableOp = false;
   if (!compileAssigningOp(currentField, retVal, nillableOp))
      scope.raiseError(errInvalidOperation, node);

   if (nillableOp)
      scope.raiseWarning(WARNING_LEVEL_1, wrnReturningNillable, node);

   writeObjectInfo(contextField, node);
   writer->appendNode(BuildKey::SavingStackDump);

   // saving local variables
   for (auto local_it = smScope->localMappings.start(); !local_it.eof(); ++local_it) {
      bool dummy = false;
      compileAssigningOp({ ObjectKind::Field, (ref_t)*local_it }, { ObjectKind::Local, (ref_t)local_it.key() }, dummy);
   }

   // returning true
   writeObjectInfo({ ObjectKind::Singleton, { scope.moduleScope->branchingInfo.typeRef }, scope.moduleScope->branchingInfo.trueRef });

   writer->appendNode(BuildKey::goingToEOP);

   writer->closeNode();
   writer->closeNode();
}

ObjectInfo Compiler::Expression::compileIndexAssignOperation(SyntaxNode node, SyntaxNode rnode, int operatorId, ref_t expectedRef)
{
   SyntaxNode lnode = node.firstChild();
   SyntaxNode inode = lnode.nextNode();

   //BuildKey   op = BuildKey::None;
   ObjectInfo loperand = compile(lnode, 0,
      EAttr::Parameter | EAttr::RetValExpected | EAttr::LookaheadExprMode);
   ObjectInfo ioperand = compile(inode, 0,
      EAttr::Parameter | EAttr::RetValExpected | EAttr::LookaheadExprMode);
   ObjectInfo roperand = compile(rnode, 0,
      EAttr::Parameter | EAttr::RetValExpected | EAttr::LookaheadExprMode);

   // get the array item
   ArgumentsInfo arguments;
   arguments.add(loperand);
   arguments.add(ioperand);

   ObjectInfo tempInfo = compileOperation(node, arguments, INDEX_OPERATOR_ID, 0);

   // make an operation with it
   switch (operatorId) {
   case ADD_ASSIGN_OPERATOR_ID:
      operatorId = ADD_OPERATOR_ID;
      break;
   case SUB_ASSIGN_OPERATOR_ID:
      operatorId = SUB_OPERATOR_ID;
      break;
   case MUL_ASSIGN_OPERATOR_ID:
      operatorId = MUL_OPERATOR_ID;
      break;
   case DIV_ASSIGN_OPERATOR_ID:
      operatorId = DIV_OPERATOR_ID;
      break;
   default:
      break;
   }

   arguments.clear();
   arguments.add(tempInfo);
   arguments.add(roperand);
   tempInfo = compileOperation(node, arguments, operatorId, 0);

   // set the updated array item
   arguments.clear();
   arguments.add(loperand);
   arguments.add(tempInfo);
   arguments.add(ioperand);

   return compileOperation(node, arguments, SET_INDEXER_OPERATOR_ID, expectedRef);
}

ObjectInfo Compiler::Expression::compileAssignOperation(SyntaxNode node, int operatorId, ref_t expectedRef)
{
   SyntaxNode lnode = node.firstChild();
   SyntaxNode rnode = lnode.nextNode();

   if (lnode == SyntaxKey::IndexerOperation) {
      // HOTFIX : if it is an operation with an array item
      return compileIndexAssignOperation(lnode, rnode, operatorId, expectedRef);
   }

   ObjectInfo loperand = compile(lnode, 0, EAttr::Parameter);
   ObjectInfo roperand = {};

   size_t     argLen = 1;
   ref_t      arguments[2] = {};
   arguments[0] = loperand.typeInfo.typeRef;

   if (rnode != SyntaxKey::None) {
      roperand = compile(rnode, 0, EAttr::Parameter);
      arguments[1] = roperand.typeInfo.typeRef;
      argLen++;
   }

   ref_t dummy = 0;
   BuildKey op = compiler->_logic->resolveOp(*scope.moduleScope, operatorId, false, arguments, argLen, dummy);
   // !! temporal : use weak operation when assigning outer variable requiring a special type of unboxing (to avoid duplicate boxing)
   if (op != BuildKey::None && loperand.mode != TargetMode::LocalAddressUnboxingRequired) {
      // HTOFIX : mutable operation is not allowed for read-only loperand
      if (isReadOnlyOperand(loperand.kind) && isLOperandMutable(operatorId))
         scope.raiseError(errAssigningRealOnly, node);

      // box argument locally if required
      loperand = boxArgumentLocally(loperand, true, true);

      if (roperand.kind != ObjectKind::Unknown) {
         roperand = boxArgumentLocally(roperand, true, false);

         writeObjectInfo(roperand, node);

         writer->appendNode(BuildKey::SavingInStack, 0);
      }

      writer->newNode(op, loperand.argument);
      writer->appendNode(BuildKey::OperatorId, operatorId);
      writer->closeNode();

      scope.reserveArgs(2);
   }
   else {
      switch (operatorId) {
         case ADD_ASSIGN_OPERATOR_ID:
            operatorId = ADD_OPERATOR_ID;
            break;
         case SUB_ASSIGN_OPERATOR_ID:
            operatorId = SUB_OPERATOR_ID;
            break;
         case MUL_ASSIGN_OPERATOR_ID:
            operatorId = MUL_OPERATOR_ID;
            break;
         case DIV_ASSIGN_OPERATOR_ID:
            operatorId = DIV_OPERATOR_ID;
            break;
         case INC_OPERATOR_ID:
            operatorId = ADD_OPERATOR_ID;
            roperand = { ObjectKind::IntLiteral, { V_INT32 }, ::mapIntConstant(scope.moduleScope, 1), 1 };
            break;
         case DEC_OPERATOR_ID:
            operatorId = SUB_OPERATOR_ID;
            roperand = { ObjectKind::IntLiteral, { V_INT32 }, ::mapIntConstant(scope.moduleScope, 1), 1 };
            break;
         default:
            break;
      }

      mssg_t message = Compiler::resolveOperatorMessage(scope.moduleScope, operatorId);
      assert(message != 0);

      ArgumentsInfo messageArguments;
      messageArguments.add(loperand);

      if (roperand.kind != ObjectKind::Unknown)
         messageArguments.add(roperand);

      ObjectInfo opVal = compileWeakOperation(node, arguments, 2, loperand,
         messageArguments, message, expectedRef);

      bool nillableOp = false;
      if (!compileAssigningOp(loperand, opVal, nillableOp))
         scope.raiseError(errInvalidOperation, node);

      if (nillableOp)
         handleNillableAssign(node, opVal);
   }

   return loperand;
}

ObjectInfo Compiler::Expression::compileBoolOperation(SyntaxNode node, int operatorId)
{
   SyntaxNode lnode = node.firstChild();
   SyntaxNode rnode = lnode.nextNode();

   ObjectInfo loperand = {};

   bool condOp = isConditionalOp(lnode.key);
   bool nativeOp = false;
   if (!condOp) {
      // If it is not a comparison operation
      // we have to define if native short-circuit evaluation can be used
      loperand = compile(lnode, 0, EAttr::Parameter);

      nativeOp = compiler->_logic->isCompatible(*scope.moduleScope,
         { scope.moduleScope->branchingInfo.typeRef }, loperand.typeInfo, CompatibleMode::IgnoreNils);
   }
   else nativeOp = true;

   if (nativeOp) {
      writer->newNode(BuildKey::ShortCircuitOp, operatorId);

      writer->appendNode(BuildKey::TrueConst, scope.moduleScope->branchingInfo.trueRef);
      writer->appendNode(BuildKey::FalseConst, scope.moduleScope->branchingInfo.falseRef);

      writer->newNode(BuildKey::Tape);
      if (loperand.kind == ObjectKind::Unknown)
         loperand = compile(lnode, scope.moduleScope->branchingInfo.typeRef, EAttr::None);

      writeObjectInfo(loperand, node);

      writer->closeNode();

      if (operatorId != AND_OPERATOR_ID && branchVerification != nullptr) {
         // !! if it is OR operation, the verification must be cleared
         branchVerification->forTrueBranch()->clear();
      }

      writer->newNode(BuildKey::Tape);
      writeObjectInfo(compile(rnode, scope.moduleScope->branchingInfo.typeRef, EAttr::None), node);
      writer->closeNode();

      writer->closeNode();

      return { ObjectKind::Object, { scope.moduleScope->branchingInfo.typeRef }, 0 };
   }
   else {
      // bad luck - we have to implement weak short-circuit evaluation
      // using lazy expression
      SyntaxTree tempTree;
      SyntaxTreeWriter treeWriter(tempTree);
      treeWriter.newNode(SyntaxKey::LazyOperation);
      SyntaxTree::copyNode(treeWriter, rnode, true);
      treeWriter.closeNode();

      ObjectInfo roperand = compileClosure(tempTree.readRoot(), 0, EAttr::Parameter);
      ref_t      arguments[2] =
      {
         compiler->retrieveType(scope, loperand),
         compiler->retrieveType(scope, roperand)
      };

      ArgumentsInfo messageArguments;
      messageArguments.add(loperand);
      messageArguments.add(roperand);

      mssg_t message = compiler->resolveOperatorMessage(scope.moduleScope, operatorId);
      assert(message != 0);

      return compileWeakOperation(node, arguments, 2, loperand,
         messageArguments, message, 0);
   }
}

static inline mssg_t mapTypecasting(ModuleBase* module, ref_t targetRef)
{
   ref_t signRef = module->mapSignature(&targetRef, 1, false);
   ref_t actionRef = module->mapAction(CAST_MESSAGE, signRef, false);

   return encodeMessage(actionRef, 1, CONVERSION_MESSAGE);
}

ObjectInfo Compiler::Expression::typecastObject(SyntaxNode node, ObjectInfo source, ref_t targetRef, bool nillable)
{
   if (targetRef == scope.moduleScope->buildins.superReference)
      return source;

   mssg_t typecastMssg = mapTypecasting(scope.module, targetRef);

   // if it is a weak argument
   if (nillable && !isBoxingRequired(source, false)) {
      if (!source.typeInfo.typeRef || source.typeInfo.typeRef == scope.moduleScope->buildins.superReference || source.typeInfo.nillable) {
         IdentifierString nilForward(FORWARD_PREFIX_NS, NILVALUE_FORWARD);
         writeObjectInfo(scope.mapGlobal(*nilForward));
         writer->appendNode(BuildKey::SavingInStack);
         writeObjectInfo(source, node);
         writer->appendNode(BuildKey::NilOp, ISNIL_OPERATOR_ID);
         source = saveToTempLocal({ ObjectKind::Object });
      }
   }

   ArgumentsInfo arguments;
   arguments.add(source);

   MessageCallOp callOp(this, node, source, false, false);
   callOp.initOp(typecastMssg, EAttr::None);
   ObjectInfo retVal = callOp.compile(typecastMssg, arguments, EAttr::None);
   // NOTE : typecasting message is guaranteed to return the instance of the target type
   retVal.typeInfo = { targetRef };

   return retVal;
}

ObjectInfo Compiler::Expression::compileIndexerOperation(SyntaxNode node, int operatorId, ref_t expectedRef)
{
   // HOTFIX : recognize fixed-array declaration
   SyntaxNode loperand = node.firstChild();
   if (loperand == SyntaxKey::Object) {
      ObjectInfo info = compiler->mapObject(scope, loperand, EAttr::Lookahead);
      if (info.kind == ObjectKind::NewVariable) {
         // if it is a new variable declaration - treat it like a new array
         compiler->declareVariable(scope, node, info.typeInfo, false); // !! temporal - typeref should be provided or super class

         if (compiler->_trackingUnassigned) {
            CodeScope* codeScope = Scope::getScope<CodeScope>(scope, Scope::ScopeLevel::Code);

            scope.markAsAssigned(codeScope->mapLocal(loperand.firstChild(SyntaxKey::TerminalMask).identifier()));
         }

         return {}; // !! temporally
      }
      else if (info.kind == ObjectKind::MssgLiteral) {
         return compiler->mapMessageConstant(scope, node, info.reference);
      }
      else if (info.kind == ObjectKind::ExtMssgLiteral) {
         return compiler->mapExtMessageConstant(scope, node, info.reference, info.typeInfo.elementRef);
      }
   }

   return compileOperation(node, operatorId, expectedRef, EAttr::None);
}

ObjectInfo Compiler::Expression :: compileBranchingOperation(SyntaxNode node, int operatorId, bool retValExpected, bool withoutDebugInfo)
{
   BranchVerification* oldVerification = branchVerification;

   SyntaxNode lnode = node.firstChild();
   SyntaxNode rnode = /*skipNestedExpression(*/lnode.nextNode()/*)*/;
   SyntaxNode r2node = {};
   if (operatorId == IF_ELSE_OPERATOR_ID)
      r2node = rnode.nextNode();

   BranchVerification verificationArg;
   branchVerification = &verificationArg;
   if (oldVerification) {
      copyVerifications(verificationArg.trueOnes, *oldVerification->forTrueBranch());
      copyVerifications(verificationArg.notTrueOnes, *oldVerification->forFalseBranch());
   }

   ObjectInfo loperand = compile(lnode, 0, EAttr::Parameter);

   if (!withoutDebugInfo) {
      // HOTFIX : to allow correct step over the branching statement
      writer->appendNode(BuildKey::EndStatement);
      writer->appendNode(BuildKey::VirtualBreakpoint);
   }

   auto retVal = compileBranchingOperation(node, loperand, rnode, r2node, operatorId,
      retValExpected, withoutDebugInfo);

   branchVerification = oldVerification;

   if (!withoutDebugInfo)
      writer->appendNode(BuildKey::OpenStatement); // HOTFIX : to match the closing statement

   return retVal;
}

ObjectInfo Compiler::Expression::compileLoop(SyntaxNode node, ExpressionAttribute mode)
{
   ObjectInfo retVal = { ObjectKind::Object };

   writer->newNode(BuildKey::LoopOp);

   if (!EAttrs::test(mode, EAttr::NoDebugInfo)) {
      // HOTFIX : move the breakpoint inside the loop
      auto previousNode = writer->CurrentNode().prevNode();
      if (previousNode == BuildKey::Breakpoint) {
         BuildTree::copyNode(*writer, previousNode, true);
         previousNode.setKey(BuildKey::Idle);
      }
   }

   compile(node, 0, mode);

   writer->appendNode(BuildKey::VirtualBreakpoint);

   writer->closeNode();

   return retVal;
}

ObjectInfo Compiler::Expression::compileExtern(SyntaxNode node, ExpressionAttribute mode)
{
   writer->newNode(BuildKey::ExternOp);

   compile(node, 0, mode);

   writer->closeNode();

   return { };
}

ObjectInfo Compiler::Expression :: compileCatchOperation(SyntaxNode node)
{
   ObjectInfo ehLocal = declareTempStructure({ (int)scope.moduleScope->ehTableEntrySize, false });

   SyntaxNode catchNode = node.findChild(SyntaxKey::CatchDispatch);
   SyntaxNode finallyNode = node.findChild(SyntaxKey::FinallyBlock).firstChild();
   SyntaxNode opNode = node.firstChild();
   if (opNode.existChild(SyntaxKey::ClosureBlock))
      opNode = opNode.findChild(SyntaxKey::ClosureBlock);

   writer->newNode(BuildKey::CatchOp, ehLocal.argument);

   if (finallyNode != SyntaxKey::None)
      writer->appendNode(BuildKey::StackIndex, scope.newTempLocal());

   writer->newNode(BuildKey::Tape);
   compile(opNode, 0, EAttr::TryMode);
   unboxArguments({}, false);
   writer->closeNode();

   writer->newNode(BuildKey::Tape);
   compileMessageOperationR({ObjectKind::Object},
      catchNode.firstChild().firstChild(), false);
   unboxArguments({}, true);
   writer->closeNode();

   scope.syncStack();

   if (finallyNode != SyntaxKey::None) {
      if (finallyNode.existChild(SyntaxKey::ClosureBlock))
         finallyNode = finallyNode.findChild(SyntaxKey::ClosureBlock);

      int prevAllocated1 = 0, prevAllocated2 = 0;
      scope.commitTempStack(prevAllocated1, prevAllocated2); // HOTFIX : to prevent overwritting temporal variables

      writer->newNode(BuildKey::Tape);
      compile(finallyNode, 0, EAttr::None);
      writer->closeNode();

      scope.freeTempStack(prevAllocated1, prevAllocated2);
   }

   writer->closeNode();

   return { ObjectKind::Object };
}

ObjectInfo Compiler::Expression::compileFinalOperation(SyntaxNode node, ExpressionAttribute mode)
{
   ObjectInfo ehLocal = declareTempStructure({ (int)scope.moduleScope->ehTableEntrySize, false });

   int index1 = scope.newTempLocal();

   SyntaxNode finallyNode = node.findChild(SyntaxKey::FinallyBlock).firstChild();
   SyntaxNode opNode = node.firstChild();
   if (opNode.existChild(SyntaxKey::ClosureBlock))
      opNode = opNode.findChild(SyntaxKey::ClosureBlock);

   writer->newNode(BuildKey::FinalOp, ehLocal.argument);
   writer->appendNode(BuildKey::StackIndex, index1);

   writer->newNode(BuildKey::Tape);
   compile(opNode, 0, mode | EAttr::TryMode);
   unboxArguments({}, true);
   writer->closeNode();

   scope.syncStack();

   int prevAllocated1 = 0, prevAllocated2 = 0;
   if (finallyNode != SyntaxKey::None)
      scope.commitTempStack(prevAllocated1, prevAllocated2); // HOTFIX : to prevent overwritting temporal variables

   if (finallyNode.existChild(SyntaxKey::ClosureBlock))
      finallyNode = finallyNode.findChild(SyntaxKey::ClosureBlock);

   writer->newNode(BuildKey::Tape);
   compile(finallyNode, 0, mode);
   writer->closeNode();

   if (finallyNode != SyntaxKey::None)
      scope.freeTempStack(prevAllocated1, prevAllocated2);

   writer->closeNode();

   return {};
}

ObjectInfo Compiler::Expression :: compileAltOperation(SyntaxNode node)
{
   ObjectInfo ehLocal = declareTempStructure({ (int)scope.moduleScope->ehTableEntrySize, false });

   ObjectInfo target = {};
   SyntaxNode current = node.firstChild();
   switch (current.key) {
      case SyntaxKey::MessageOperation:
      case SyntaxKey::PropertyOperation:
      {
         SyntaxNode objNode = current.firstChild();

         target = compileObject(objNode, EAttr::Parameter);

         writer->newNode(BuildKey::AltOp, ehLocal.argument);

         writer->newNode(BuildKey::Tape);
         ObjectInfo retVal = compileMessageOperationR(target, objNode.nextNode(), current == SyntaxKey::PropertyOperation);
         retVal = unboxArguments(retVal, true);
         writeObjectInfo(retVal);

         writer->closeNode();
         break;
      }
      case SyntaxKey::CodeBlock:
      case SyntaxKey::Object:
      {
         writer->newNode(BuildKey::AltOp, ehLocal.argument);

         writer->newNode(BuildKey::Tape);
         /*ObjectInfo retVal = */compile(current, 0, EAttr::Parameter);
         unboxArguments({}, true);
         writer->closeNode();

         target = { ObjectKind::Nil };
         break;
      }
      default:
         scope.raiseError(errInvalidOperation, node);
         break;
   }

   writer->newNode(BuildKey::Tape);
   SyntaxNode altNode = current.nextNode().firstChild();

   if (target.mode == TargetMode::Casting) {
      // HOTFIX : for the cast, the argument is a target
      target = compile(current.findChild(SyntaxKey::Expression),
         0, EAttr::Parameter);
   }

   ObjectInfo retVal = compileMessageOperationR(target, altNode.firstChild(), false);
   retVal = unboxArguments(retVal, true);
   writeObjectInfo(retVal);

   writer->closeNode();

   writer->closeNode();

   return { ObjectKind::Object };
}

bool Compiler::checkifSingleObject(Scope& scope, SyntaxNode loperand)
{
   if (loperand == SyntaxKey::Expression)
      loperand = loperand.firstChild();

   if (loperand == SyntaxKey::Object) {
      ObjectInfo info = mapObject(scope, loperand, EAttr::None);

      return isSingleObject(info.kind);
   }

   return false;
}

ObjectInfo Compiler::Expression::compileIsNilOperation(SyntaxNode node)
{
   ObjectInfo loperand = {};
   SyntaxNode current = node.firstChild();

   if (current == SyntaxKey::MessageOperation || current == SyntaxKey::PropertyOperation) {
      SyntaxNode objNode = current.firstChild();
      loperand = compileObject(objNode, EAttr::Parameter);

      ObjectInfo ehLocal = {};
      if (loperand.mode == TargetMode::Casting) {
         ehLocal = declareTempStructure({ (int)scope.moduleScope->ehTableEntrySize, false });

         writer->newNode(BuildKey::AltOp, ehLocal.argument);
         writer->newNode(BuildKey::Tape);
      }

      ObjectInfo retVal = compileMessageOperationR(loperand, objNode.nextNode(),
         current == SyntaxKey::PropertyOperation);

      if (ehLocal.kind != ObjectKind::Unknown) {
         writer->closeNode();

         writer->newNode(BuildKey::Tape);
         writer->appendNode(BuildKey::NilReference, 0);
         writer->closeNode();

         writer->closeNode();
      }

      loperand = saveToTempLocal(retVal);
   }
   else if (current == SyntaxKey::Object) {
      loperand = compileObject(current, EAttr::Parameter);
   }
   else {
      loperand = compile(current, 0, EAttr::Parameter | EAttr::RetValExpected);
      loperand = saveToTempLocal(loperand);
   }

   ObjectInfo roperand = {};

   SyntaxNode altNode = current.nextNode(SyntaxKey::DeclarationMask);
   // if non-branching operation is possible
   if (compiler->checkifSingleObject(scope, altNode)) {
      // COALESCE operation is used
      roperand = compile(altNode, 0, EAttr::Parameter);

      writeObjectInfo(roperand, node);
      writer->appendNode(BuildKey::SavingInStack);
      writeObjectInfo(loperand, node);
      writer->appendNode(BuildKey::NilOp, ISNIL_OPERATOR_ID);
   }
   else {
      writer->newNode(BuildKey::ShortCircuitOp, ISNIL_OPERATOR_ID);

      writer->newNode(BuildKey::Tape);
      writeObjectInfo(loperand, node);
      writer->closeNode();
      writer->newNode(BuildKey::Tape);
      roperand = compile(altNode, 0, EAttr::Parameter);
      writeObjectInfo(roperand, node);
      writer->closeNode();

      if (roperand.kind == ObjectKind::Constant) {
         // Bad luck - we have to remove already created node, because more optimal construction is possible
         writer->CurrentNode().setKey(BuildKey::Idle);
         writer->closeNode();

         writeObjectInfo(roperand, node);
         writer->appendNode(BuildKey::SavingInStack);
         writeObjectInfo(loperand, node);
         writer->newNode(BuildKey::NilOp, ISNIL_OPERATOR_ID);
      }

      writer->closeNode();
   }

   // make the expression strong-typed if the both arguments are of the same type
   TypeInfo typeInfo = {};
   if (compiler->isCompatible(scope, roperand, loperand, false, false)) {
      typeInfo = loperand.typeInfo;
      typeInfo.nillable = roperand.typeInfo.nillable;
   }

   return { ObjectKind::Object, typeInfo, 0 };
}

ObjectInfo Compiler::Expression :: compileNested(SyntaxNode node, ExpressionAttribute mode)
{
   ref_t nestedRef = mapNested(mode);

   if (node.existChild(SyntaxKey::AssignOperation)) {
      // try to implement constant
      Interpreter interpreter(scope.moduleScope, compiler->_logic);
      MetaExpression metaExpr(compiler, &scope, &interpreter);
      ObjectInfo retVal = metaExpr.generateNestedConstant(node, true, nestedRef);
      if (retVal.kind != ObjectKind::Unknown)
         return retVal;
   }
   //// allow only new and type attrobutes
   //if (nestedMode.attrs != EAttr::None && !EAttrs::test(nestedMode.attrs, EAttr::NewOp) && !EAttrs::test(nestedMode.attrs, EAttr::NewVariable))
   //   ownerScope.raiseError(errInvalidOperation, node);

   TypeInfo parentInfo = { scope.moduleScope->buildins.superReference };
   EAttrs nestedMode = { EAttr::NestedDecl };
   compiler->declareExpressionAttributes(scope, node, parentInfo, nestedMode);

   InlineClassScope classScope(&scope, nestedRef, withDebugInfo);

   compiler->compileNestedClass(*writer, classScope, node, parentInfo.typeRef);

   return compileNested(classScope, mode);
}

ObjectInfo Compiler::Expression :: compileClosure(SyntaxNode node, ref_t targetRef, ExpressionAttribute mode)
{
   BuildNode buildNode = writer->CurrentNode();
   while (buildNode != BuildKey::Root)
      buildNode = buildNode.parentNode();

   BuildTreeWriter nestedWriter(buildNode);

   LambdaClosure helper(compiler, *this, mapNested(mode), nestedWriter, targetRef);

   helper.compile(node);

   return compileNested(helper.scope, mode);
}

static inline CodeFlowMode defineTryMode(SyntaxNode node)
{
   SyntaxNode parent = node.parentNode();
   while (parent != SyntaxKey::None) {
      if (parent.key == SyntaxKey::CatchOperation || parent.key == SyntaxKey::FinalOperation) {
         return CodeFlowMode::TryCatch;
      }
      else if (parent.key == SyntaxKey::AltOperation) {
         return CodeFlowMode::TryCatch;
      }
      parent = parent.parentNode();
   }

   return CodeFlowMode::Normal;
}

ObjectInfo Compiler::Expression :: compileSubCode(SyntaxNode node, ExpressionAttribute mode, bool withoutNewScope, VerifiedMap* verified)
{
   bool retValExpected = EAttrs::testAndExclude(mode, EAttr::RetValExpected);
   bool withoutDebugInfo = EAttrs::testAndExclude(mode, EAttr::NoDebugInfo);
   bool tryMode = EAttrs::testAndExclude(mode, EAttr::TryMode);

   scope.syncStack();

   CodeScope* parentCodeScope = Scope::getScope<CodeScope>(scope, Scope::ScopeLevel::Code);
   ObjectInfo retVal = {};
   if (!withoutNewScope || tryMode) {
      CodeScope codeScope(parentCodeScope);
      if (verified)
         copyVerifications(codeScope.verifiedObjects, *verified);

      if (tryMode) {
         codeScope.flowMode = defineTryMode(node);
      }

      retVal = compiler->compileCode(*writer, codeScope, node, retValExpected, withoutDebugInfo);

      codeScope.syncStack(parentCodeScope);
   }
   else retVal = compiler->compileCode(*writer, *parentCodeScope, node, retValExpected, withoutDebugInfo);

   if (!retValExpected) {
      retVal = { ObjectKind::Object };
   }

   return retVal;
}

ObjectInfo Compiler::Expression :: compileCollection(SyntaxNode node, SyntaxNode current, ref_t collectionTypeRef, bool constOne)
{
   ClassInfo collectionInfo;
   compiler->_logic->defineClassInfo(*scope.moduleScope, collectionInfo, collectionTypeRef, false, true);

   if (!test(collectionInfo.header.flags, elDynamicRole))
      scope.raiseError(errInvalidOperation, node);

   if (constOne && node.arg.reference) {
      bool byValue = compiler->_logic->isEmbeddableArray(*scope.moduleScope, collectionTypeRef);

      return { byValue ? ObjectKind::Constant : ObjectKind::ConstArray, { collectionTypeRef }, node.arg.reference };
   }

   decltype(auto) fieldInfo = *(collectionInfo.fields.start());
   ref_t elementTypeRef = compiler->resolveStrongType(scope, { fieldInfo.typeInfo.elementRef });

   auto sizeInfo = compiler->_logic->defineStructSize(collectionInfo);
   ArgumentsInfo arguments;
   EAttr paramMode = EAttr::Parameter;
   while (current != SyntaxKey::None) {
      if (current == SyntaxKey::Expression) {
         auto argInfo = compile(current, elementTypeRef, paramMode);
         //ref_t argRef = retrieveStrongType(scope, argInfo);
         //if (signatureLen >= ARG_COUNT) {
         //   signatureLen++;
         //}
         //else if (argRef) {
         //   signatures[signatureLen++] = argRef;
         //}
         //else signatures[signatureLen++] = superReference;

         arguments.add(argInfo);
      }

      current = current.nextNode();
   }

   bool structMode = false;
   if (sizeInfo.size < 0) {
      structMode = true;
      writer->newNode(BuildKey::CreatingStruct, arguments.count_pos() * -sizeInfo.size);
   }
   else if (sizeInfo.size == 0) {
      // box the collection items
      for (size_t i = 0; i < arguments.count(); i++) {
         arguments[i] = boxArgument(arguments[i], false, true, false);
      }

      writer->newNode(BuildKey::CreatingClass, arguments.count_pos());
   }
   else scope.raiseError(errInvalidOperation, node);
   writer->appendNode(BuildKey::Type, collectionTypeRef);
   writer->closeNode();

   if (structMode) {
      writer->appendNode(BuildKey::SavingInStack, 0);

      for (size_t i = 0; i < arguments.count(); i++) {
         writeObjectInfo(arguments[i], node);
         writer->newNode(BuildKey::CopyingItem, -sizeInfo.size);
         writer->appendNode(BuildKey::Value, (pos_t)i);
         writer->closeNode();
      }

      writer->appendNode(BuildKey::Argument, 0);
   }
   else {
      for (size_t i = 0; i < arguments.count(); i++) {
         writer->appendNode(BuildKey::SavingInStack, 0);
         writeObjectInfo(arguments[i], node);
         writer->appendNode(BuildKey::AccSwapping);
         writer->appendNode(BuildKey::FieldAssigning, (pos_t)i);
      }
   }

   return { ObjectKind::Object, { collectionTypeRef }, 0 };
}

ObjectInfo Compiler::Expression :: compileCollection(SyntaxNode node, ExpressionAttribute mode, ref_t targetRef)
{
   bool constOne = EAttrs::testAndExclude(mode, EAttr::ConstantExpr);

   // HOTFIX : if the constant array was already declared, no need to create it again
   if (!constOne || !node.arg.reference) {
      Interpreter interpreter(scope.moduleScope, compiler->_logic);
      ObjectInfo evalRetVal = compiler->evalExpression(interpreter, scope, node.parentNode(), { targetRef, 0, false, false, constOne }, true);
      if (evalRetVal.kind == ObjectKind::Constant || evalRetVal.kind == ObjectKind::ConstArray)
         return evalRetVal;
   }

   SyntaxNode current = node.firstChild();

   ObjectInfo objectInfo = compileObject(node.firstChild(), EAttr::NestedDecl | EAttr::ProbeMode);
   if (objectInfo.typeInfo.typeRef == V_AUTO && targetRef)
      objectInfo.typeInfo = { targetRef };

   if (objectInfo.kind != ObjectKind::Class || objectInfo.typeInfo.typeRef == V_AUTO)
      scope.raiseError(errInvalidOperation, node);

   ref_t collectionTypeRef = compiler->resolveStrongType(scope, objectInfo.typeInfo);
   return compileCollection(node, current, collectionTypeRef, constOne);
}

/*
void Compiler::Expression :: compileSwitchOperation(SyntaxNode node, bool withoutDebugInfo)
{
   current = current.nextNode();
   while (current != SyntaxKey::None) {
      switch (current.key) {
         case SyntaxKey::SwitchOption:
         {
            SyntaxNode optionNode = current.firstChild();

            writer->newNode(BuildKey::SwitchOption);

            int operator_id = EQUAL_OPERATOR_ID;
            ObjectInfo value = compiler->evalExpression(interpreter, scope, optionNode, {});
            arguments.clear();
            arguments.add(loperand);
            arguments.add(value);
            ObjectInfo retVal = compileOperation(node, arguments, operator_id, 0);

            compileBranchingOperation(node, retVal, optionNode.nextNode(), {}, IF_OPERATOR_ID, false, false);

            writer->closeNode();

            break;
         }
         case SyntaxKey::SwitchLastOption:
            writer->newNode(BuildKey::ElseOption);

            compileSubCode(current.firstChild(), EAttr::None);

            writer->closeNode();
            break;
         default:
            assert(false);
            break;
      }

      current = current.nextNode();
   }

   writer->closeNode();

   if (!withoutDebugInfo)
      writer->appendNode(BuildKey::OpenStatement);
}
*/

static inline ref_t defineOutputType(ObjectInfo& val, ref_t targetRef)
{
   if (!targetRef) {
      return val.typeInfo.typeRef;
   }
   else if (targetRef != val.typeInfo.typeRef) {
      return 0;
   }

   return targetRef;
}

ObjectInfo Compiler::Expression :: compileSwitchOperation(SyntaxNode node, ref_t targetRef, bool retValExpected, bool withoutDebugInfo)
{
   ObjectInfo retVal = retValExpected ? ObjectInfo{ ObjectKind::Object } : ObjectInfo{};

   EAttr codeMode = withoutDebugInfo ? EAttr::NoDebugInfo : EAttr::None;

   Interpreter interpreter(scope.moduleScope, compiler->_logic);
   ArgumentsInfo arguments;

   SyntaxNode current = node.firstChild();

   ObjectInfo loperand = compiler->evalExpression(interpreter, scope, current, {}, true);
   if (loperand.kind != ObjectKind::Unknown) {
      SyntaxNode resolvedCode = compiler->evalSwitch(interpreter, scope, current.nextNode(), loperand);
      switch (resolvedCode.key) {
         case SyntaxKey::SwitchCode:
            compileSubCode(resolvedCode.firstChild(), codeMode);
            return retVal;
         case SyntaxKey::Expression:
            return compile(resolvedCode.firstChild(), targetRef, retValExpected ? EAttr::RetValExpected | codeMode : codeMode);
         default:
            break;
      }
   }

   loperand = compileObject(current, EAttr::Parameter);

   if (!withoutDebugInfo) {
      writer->appendNode(BuildKey::EndStatement);
      writer->appendNode(BuildKey::VirtualBreakpoint);
   }

   writer->newNode(BuildKey::Switching);

   current = current.nextNode();
   while (current != SyntaxKey::None) {
      switch (current.key) {
         case SyntaxKey::SwitchValue:
         {
            SyntaxNode optionNode = current.firstChild();

            writer->newNode(BuildKey::SwitchOption);
            int operator_id = EQUAL_OPERATOR_ID;
            ObjectInfo value = compiler->evalExpression(interpreter, scope, optionNode, {});
            arguments.clear();
            arguments.add(loperand);
            arguments.add(value);
            ObjectInfo lvalue = compileOperation(node, arguments, operator_id, 0);

            SyntaxNode codeNode = current.nextNode();
            if (codeNode == SyntaxKey::SwitchCode) {
               codeNode = codeNode.firstChild();
            }
            else {
               codeNode.injectNode(SyntaxKey::Expression);
               codeNode.injectNode(SyntaxKey::CodeBlock);
               codeNode.setKey(SyntaxKey::ClosureBlock);
            }

            ObjectInfo bvalue = compileBranchingOperation(node, lvalue, codeNode, {}, IF_OPERATOR_ID, retValExpected, withoutDebugInfo);
            if (retValExpected)
               targetRef = defineOutputType(bvalue, targetRef);

            writer->closeNode();
            current = current.nextNode();
            break;
         }
         case SyntaxKey::SwitchCode:
            writer->newNode(BuildKey::ElseOption);
            retVal = compileSubCode(current.firstChild(), codeMode);
            writer->closeNode();
            break;
         case SyntaxKey::Expression:
         {
            writer->newNode(BuildKey::ElseOption);
            if (targetRef && isPrimitiveRef(targetRef))
               targetRef = compiler->resolveStrongType(scope, { targetRef });

            ObjectInfo bvalue = compile(current.firstChild(), targetRef,
               retValExpected ? EAttr::RetValExpected | codeMode : codeMode);
            if (retValExpected)
               targetRef = defineOutputType(bvalue, targetRef);

            writer->closeNode();
            break;
         }
         default:
            assert(false);
            break;
      }

      current = current.nextNode();
   }

   writer->closeNode();

   if (!withoutDebugInfo)
      writer->appendNode(BuildKey::OpenStatement);

   retVal.typeInfo = { targetRef };
   return retVal;
}

ObjectInfo Compiler::Expression :: compileAddressOperation(SyntaxNode node, ref_t/* targetRef*/)
{
   ObjectInfo info = compile(node, {}, EAttr::None);

   return saveAddressToTemplocal(info);
}

ObjectInfo Compiler::Expression :: compileClosureOperation(SyntaxNode node, ref_t targetRef)
{
   ClassScope* classScope = Scope::getScope<ClassScope>(scope, Scope::ScopeLevel::Class);
   if (!classScope) {
      scope.raiseError(errInvalidOperation, node);

      return {}; // !! shouild never reach it; added to make the compiler happy
   }      

   // check the message name
   mssg_t targetMessage = 0;
   ustr_t methodName;
   SyntaxNode objNode = node.firstChild().firstChild();
   if (objNode.key == SyntaxKey::Object && objNode.firstChild() == SyntaxKey::identifier) {
      methodName = objNode.firstChild().identifier();
   }
   else scope.raiseError(errInvalidOperation, node);

   // find the method to be invoked
   for (auto it = classScope->info.methods.start(); !it.eof(); ++it) {
      mssg_t m = it.key();
      ref_t dummy = 0;
      ref_t signRef = getAction(m);
      ustr_t actionName = scope.module->resolveAction(signRef, dummy);
      if (actionName.compare(methodName)) {
         targetMessage = encodeMessage(scope.module->mapAction(actionName, 0, false), getArgCount(m), getFlags(m));

         break;
      }
   }

   ustr_t targetArg = nullptr;
   SyntaxKey targetKey = SyntaxKey::None;

   if (!targetMessage) {
      ObjectInfo function = scope.mapIdentifier(methodName, false, EAttr::None);
      if (function.kind == ObjectKind::Singleton) {
         targetArg = methodName;
         targetKey = SyntaxKey::identifier;

         //int dummy = 0;
         targetMessage = compiler->_logic->resolveFunctionSingleDispatch(*scope.moduleScope, function.reference/*, dummy*/);
      }
      else if (function.kind == ObjectKind::InternalCallback)
         return function;
   }
   else {
      targetArg = *scope.moduleScope->selfVar;
      targetKey = SyntaxKey::identifier;
   }

   if (!targetMessage)
      scope.raiseError(errInvalidOperation, node);

   SyntaxTree classTree;
   SyntaxTreeWriter classWriter(classTree);

   // build the closure
   classWriter.newNode(SyntaxKey::Root);

   SyntaxNode rootNode = classWriter.CurrentNode();
   compiler->injectMethodInvoker(scope, rootNode, targetMessage, targetKey, targetArg);

   classWriter.closeNode();

   return compileClosure(rootNode.firstChild(), targetRef, EAttr::None);
}

ObjectInfo Compiler::Expression::compileTupleCollection(SyntaxNode node, ref_t targetRef)
{
   ArgumentsInfo arguments;
   EAttr paramMode = EAttr::Parameter;

   SyntaxNode current = node.firstChild();
   while (current != SyntaxKey::None) {
      if (current == SyntaxKey::Expression) {
         auto argInfo = compile(current, 0, paramMode);

         arguments.add(argInfo);
      }

      current = current.nextNode();
   }

   ref_t tupleRef = compiler->resolveTupleClass(scope, node, arguments);

   if (compiler->_logic->isTemplateCompatible(*scope.moduleScope, targetRef, tupleRef, true))
      tupleRef = targetRef;

   writer->newNode(BuildKey::CreatingClass, arguments.count_pos());
   writer->appendNode(BuildKey::Type, tupleRef);
   writer->closeNode();

   for (size_t i = 0; i < arguments.count(); i++) {
      writer->appendNode(BuildKey::SavingInStack, 0);
      writeObjectInfo(arguments[i], node);
      writer->appendNode(BuildKey::AccSwapping);
      writer->appendNode(BuildKey::FieldAssigning, (pos_t)i);
   }

   return { ObjectKind::Object, { tupleRef }, 0 };
}

ObjectInfo Compiler::Expression::compileKeyValue(SyntaxNode node/*, ExpressionAttribute mode*/)
{
   SyntaxTree tempTree;
   SyntaxTreeWriter treeWriter(tempTree);
   treeWriter.newNode(SyntaxKey::NestedBlock);
   treeWriter.newNode(SyntaxKey::Method);

   treeWriter.appendNode(SyntaxKey::Attribute, V_GETACCESSOR);
   treeWriter.newNode(SyntaxKey::Name);
   SyntaxTree::copyNode(treeWriter, node.findChild(SyntaxKey::Object), false);
   treeWriter.closeNode();

   treeWriter.newNode(SyntaxKey::ReturnExpression);
   SyntaxTree::copyNode(treeWriter, node.findChild(SyntaxKey::Expression), true);
   treeWriter.closeNode();

   treeWriter.closeNode();
   treeWriter.closeNode();

   return compileNested(tempTree.readRoot(), EAttr::None);
}

ObjectInfo Compiler::Expression::compileTupleAssigning(SyntaxNode node)
{
   ArgumentsInfo targets;
   ArgumentsInfo arguments;

   SyntaxNode current = node.firstChild();
   if (current == SyntaxKey::TupleCollection) {
      SyntaxNode identNode = current.firstChild();
      while (identNode != SyntaxKey::None) {
         SyntaxNode objNode = identNode.firstChild();
         if (objNode == SyntaxKey::Object) {
            targets.add(compiler->mapObject(scope, objNode, EAttr::None));
         }
         else scope.raiseError(errInvalidOperation, identNode);

         identNode = identNode.nextNode();
      }

      current = current.nextNode();
   }
   else {
      targets.add(compiler->mapObject(scope, current, EAttr::None));
      current = current.nextNode();
      while (current == SyntaxKey::SubVariable) {
         ObjectInfo subVar = compiler->mapObject(scope, current, EAttr::NewVariable | EAttr::IgnoreDuplicate);
         if (subVar.kind == ObjectKind::Unknown)
            scope.raiseError(errUnknownObject, current);

         targets.add(subVar);

         current = current.nextNode();
      }
   }

   ObjectInfo exprVal = compile(current, 0, EAttr::Parameter);
   for (pos_t i = 0; i < targets.count_pos(); i++) {
      arguments.clear();
      arguments.add(exprVal);
      arguments.add({ ObjectKind::IntLiteral, { V_INT32 }, ::mapIntConstant(scope.moduleScope, i), i });

      ObjectInfo targetVar = targets[i];

      ref_t actionRef = scope.module->mapAction(REFER_MESSAGE, 0, false);
      mssg_t getter = encodeMessage(actionRef, 2, 0);

      MessageCallOp callOp(this, node, exprVal, false, false);
      callOp.initOp(getter, EAttr::None);
      ObjectInfo sourceVar = callOp.compile(getter, arguments, EAttr::None);

      bool nillableOp = false;
      compileAssigningOp(targetVar, sourceVar, nillableOp);
      if (nillableOp)
         handleNillableAssign(node, sourceVar);
   }

   return exprVal;
}

ObjectInfo Compiler::Expression :: validateObject(SyntaxNode node, ObjectInfo retVal, ref_t targetRef, bool noPrimitives,
   bool paramMode, bool dynamicRequired, bool nillable)
{
   if (!targetRef && retVal.typeInfo.isPrimitive() && noPrimitives) {
      targetRef = compiler->resolveStrongType(scope, retVal.typeInfo);
   }

   if ((paramMode || targetRef) && hasToBePresaved(retVal)) {
      retVal = saveToTempLocal(retVal);
   }
   if (targetRef) {
      if (retVal.kind == ObjectKind::VArgParam && retVal.mode == TargetMode::UnboxingAndTypecastingVarArgument
         && retVal.typeInfo.elementRef == targetRef)
      {
         // HOTFIX : allow to pass the check for explicit variadic argument typecasting
         return retVal;
      }

      retVal = convertObject(node, retVal, targetRef, dynamicRequired, false, nillable, false);
      if (paramMode && hasToBePresaved(retVal))
         retVal = saveToTempLocal(retVal);
   }

   return retVal;
}

ObjectInfo Compiler::Expression::compileNewOp(SyntaxNode node, ObjectInfo source, ref_t signRef, ArgumentsInfo& arguments)
{
   MessageCallOp callOp(this, node, source, false, false);
   callOp.initOp(0, EAttr::None, signRef);

   if (source.kind == ObjectKind::ConstantLiteral) {
      IdentifierString valueStr(scope.module->resolveConstant(source.reference));
      IdentifierString postfix;

      postfix.append(valueStr[valueStr.length() - 1]);
      valueStr.truncate(valueStr.length() - 1);

      arguments.add({ ObjectKind::StringLiteral,
         { scope.moduleScope->buildins.literalReference }, scope.module->mapConstant(*valueStr) });

      postfix.append(CONSTRUCTOR_MESSAGE);

      ref_t ctrSignRef = scope.module->mapSignature(&scope.moduleScope->buildins.literalReference, 1, false);
      mssg_t conversionMssg = encodeMessage(scope.module->mapAction(*postfix, ctrSignRef, false), 1, FUNCTION_MESSAGE);

      NamespaceScope* nsScope = Scope::getScope<NamespaceScope>(scope, Scope::ScopeLevel::Namespace);
      auto constInfo = nsScope->extensions.get(conversionMssg);
      if (constInfo.value1) {
         source = compiler->mapClassSymbol(scope, constInfo.value1);
         callOp.overrideOp(constInfo.value2);
         callOp.overrideTarget(source);
      }
      else scope.raiseError(errInvalidOperation, node);
   }
   else callOp.overrideOp(overwriteArgCount(scope.moduleScope->buildins.constructor_message, arguments.count_pos()));

   ObjectInfo retVal = callOp.compile(callOp.getOpMessageId(), arguments, EAttr::StrongResolved | EAttr::NoExtension | EAttr::CheckShortCircle);

   if (arguments.count_pos() < 2 && (source.kind == ObjectKind::Class || source.kind == ObjectKind::ClassSelf)) {
      pos_t argCount = arguments.count_pos() + 1;
      ref_t signature[2] = { source.reference, 0 };
      if (argCount == 2)
         signature[1] = compiler->resolveStrongType(scope, arguments[0].typeInfo);

      mssg_t inplaceMessage = encodeMessage(
         scope.module->mapAction(CONSTRUCTOR_MESSAGE,
            scope.module->mapSignature(signature, argCount, false), false), argCount, STATIC_MESSAGE);

      CheckMethodResult result = {};
      if (MessagingLogic::resolveCallType(*scope.moduleScope,
         compiler->resolveStrongType(scope, source.typeInfo), inplaceMessage, result))
      {
         writer->appendNode(BuildKey::InplaceCall, result.message);
      }
   }

   // HOTFIX : to use weak reference for the created class
   retVal.typeInfo = { source.reference };

   return retVal;
}

bool Compiler::Expression :: setSignatureElement(ObjectInfo argInfo, ref_t* signatures, size_t& signatureLen,
   ArgumentListType& argListType, bool lastVArg, bool isNillable)
{
   if ((argInfo.mode == TargetMode::UnboxingVarArgument || argInfo.mode == TargetMode::UnboxingAndTypecastingVarArgument) && signatureLen < ARG_COUNT) {
      if (argInfo.typeInfo.elementRef) {
         signatures[signatureLen++] = argInfo.typeInfo.elementRef;
      }
      else signatures[signatureLen++] = scope.moduleScope->buildins.superReference;

      if (argListType == ArgumentListType::Normal) {
         argListType = argInfo.mode == TargetMode::UnboxingVarArgument
            ? ArgumentListType::VariadicArgList : ArgumentListType::VariadicArgListWithTypecasting;
      }
      else return false;
   }
   else if (isNillable && argInfo.kind == ObjectKind::Nil) {
      // pass nil as strong typed one
      signatureLen++;
   }
   else {
      ref_t argRef = compiler->resolveStrongType(scope, argInfo.typeInfo);
      if (signatureLen >= ARG_COUNT || lastVArg) {
         // for variadic last argument - do not overwrite the signature
         signatureLen++;
      }
      else if (argRef) {
         signatures[signatureLen++] = argRef;
      }
      else signatures[signatureLen++] = scope.moduleScope->buildins.superReference;
   }
   return true;
}

ObjectInfo Compiler::Expression :: compileRuntimeSpreadOperation(SyntaxNode current)
{
   if (isSimpleNode(current)) {
      current = current.firstChild(SyntaxKey::ScopeMask);
   }
   else scope.raiseError(errInvalidOperation, current);

   ObjectInfo retVal = compile(current, 0, EAttr::Parameter | EAttr::RetValExpected | EAttr::NoPrimitives);

   if(!compiler->_logic->isCompatible(*scope.moduleScope, { V_OBJARRAY }, retVal.typeInfo, CompatibleMode::IgnoreNils | CompatibleMode::CheckElement))
      scope.raiseError(errInvalidOperation, current);

   if (retVal.kind != ObjectKind::Local && retVal.kind != ObjectKind::TempLocal) {
      retVal = saveToTempLocal(retVal);
   }

   return retVal;
}

ref_t Compiler::Expression :: compileMessageArguments(SyntaxNode current, ArgumentsInfo& arguments, ref_t expectedSignRef, ExpressionAttribute mode,
   ArgumentListType& argListType, int nillableArgs)
{
   bool variadicArg = EAttrs::testAndExclude(mode, EAttr::WithVariadicArg);
   bool allowGenericSignature = EAttrs::testAndExclude(mode, EAttr::AllowGenericSignature);

   EAttr paramMode = EAttr::Parameter | EAttr::RetValExpected;
   if (EAttrs::testAndExclude(mode, EAttr::NoPrimitives))
      paramMode = paramMode | EAttr::NoPrimitives;

   // compile the message argument list
   ref_t signatures[ARG_COUNT] = { 0 };
   size_t signatureLen = 0;
   ref_t superReference = scope.moduleScope->buildins.superReference;

   size_t signatureMaxLength = 0;
   if (expectedSignRef)
      signatureMaxLength = scope.module->resolveSignature(expectedSignRef, signatures);

   int argMask = 1;
   while (current != SyntaxKey::None) {
      if (current == SyntaxKey::Expression) {
         if (variadicArg && signatureLen == signatureMaxLength && signatureLen > 0) {
            // for variadic last argument - stay at the same position
            signatureLen--;
            argMask >>= 1;
         }

         // try to recognize the message signature
         // NOTE : signatures[signatureLen] contains expected parameter type if expectedSignRef is provided
         bool isNillable = test(nillableArgs, argMask);
         auto argInfo = compile(current, signatures[signatureLen],
            paramMode | (isNillable ? EAttr::Nillable : EAttr::None));

         if (!setSignatureElement(argInfo, signatures, signatureLen, argListType,
            variadicArg && signatureLen == signatureMaxLength - 1, isNillable))
         {
            scope.raiseError(errInvalidOperation, current);
         }

         arguments.add(argInfo);
         argMask <<= 1;
      }
      else if (current == SyntaxKey::SpreadOperation) {
         // NOTE : temporally, message must have only a single argument with spread operator
         if (argMask != 1 || current.nextNode() == SyntaxKey::Expression)
            scope.raiseError(errInvalidOperation, current);

         auto argInfo = compileRuntimeSpreadOperation(current);
         arguments.add(argInfo);

         argListType = ArgumentListType::SpreadingArgList;
         // the mesage must be weak
         signatureLen = 0;
      }

      current = current.nextNode();
   }

   if (signatureLen > 0 && signatureLen <= ARG_COUNT) {
      bool anonymous = true;
      for (ref_t i = 0; i < signatureLen; i++) {
         if (signatures[i] != superReference || allowGenericSignature) {
            anonymous = false;
            break;
         }
      }
      if (!anonymous)
         return scope.module->mapSignature(signatures, signatureLen, false);
   }

   return 0;
}

ObjectInfo Compiler::Expression :: compileExternalOp(SyntaxNode node, ObjectInfo& source,
   ArgumentsInfo& arguments, TypeInfo expectedType)
{
   auto externalInfo = compiler->mapExternal(scope, node, source);
   bool stdCall = externalInfo.type == ExternalType::WinApi;

   pos_t count = arguments.count_pos();

   writer->appendNode(BuildKey::Allocating,
      align(count, scope.moduleScope->stackAlignment));

   TypeInfo retType = { V_INT32 };
   ref_t intArgType = 0;
   BuildKey intArgOp = BuildKey::None;
   switch (scope.moduleScope->ptrSize) {
      case 4:
         intArgType = V_INT32;
         intArgOp = BuildKey::SavingNInStack;
         break;
      case 8:
         retType = { V_INT64 };
         intArgType = V_INT64;
         intArgOp = BuildKey::SavingLInStack;
         break;
      default:
         assert(false);
         break;
   }

   for (pos_t i = count; i > 0; i--) {
      ObjectInfo arg = boxArgumentLocally(arguments[i - 1], true, false);

      writeObjectInfo(arg, node);
      switch (arg.kind) {
         case ObjectKind::IntLiteral:
            writer->appendNode(BuildKey::SavingNInStack, i - 1);
            break;
         case ObjectKind::InternalCallback:
            writer->appendNode(BuildKey::SavingInStack, i - 1);
            break;
         default:
            if (compiler->_logic->isCompatible(*scope.moduleScope, { intArgType },
               arg.typeInfo, CompatibleMode::IgnoreNils))
            {
               writer->appendNode(intArgOp, i - 1);
            }
            else if (CompilerLogic::isPrimitiveExternalArg(*scope.moduleScope, arg.typeInfo)) {
               writer->appendNode(BuildKey::SavingNInStack, i - 1);
            }
            else writer->appendNode(BuildKey::SavingInStack, i - 1); // !! temporally - passing dynamic references to the exteranl routines should not be allowed
            break;
      }
   }

   if (!externalInfo.reference) {
      // if the target is a function pointer
      source = boxArgumentLocally(source, true, false);
      writeObjectInfo(source);
      writer->newNode(BuildKey::ExtVarCallOp);
   }
   else writer->newNode(BuildKey::ExtCallOp, externalInfo.reference);

   BuildNode opNode = writer->CurrentNode();

   writer->appendNode(BuildKey::Count, count);

   writer->closeNode();

   if (!stdCall)
      writer->appendNode(BuildKey::Freeing, align(count,
         scope.moduleScope->stackAlignment));

   if (compiler->_logic->isCompatible(*scope.moduleScope, retType, expectedType, CompatibleMode::IgnoreNils)) {
      retType = expectedType;
   }
   else if (retType.typeRef == V_INT64 &&
      compiler->_logic->isCompatible(*scope.moduleScope, { V_INT32 }, expectedType, CompatibleMode::IgnoreNils))
   {
      // HOTFIX 64bit : allow to convert the external operation to int32
      retType = expectedType;
   }
   else if (retType.typeRef == V_INT32 &&
      compiler->_logic->isCompatible(*scope.moduleScope, { V_INT64 }, expectedType, CompatibleMode::IgnoreNils))
   {
      retType = expectedType;

      // HOTFIX : special case - returning long in 32 bit mode
      opNode.appendChild(BuildKey::LongMode);
   }
   else if (compiler->_logic->isCompatible(*scope.moduleScope, { V_FLOAT64 }, expectedType, CompatibleMode::IgnoreNils)) {
      retType = expectedType;

      return { ObjectKind::FloatExtern, retType, 0 };
   }

   return { ObjectKind::Extern, retType, 0 };
}

void Compiler::Expression :: compileNestedInitializing(InlineClassScope& classScope, ref_t nestedRef, int& preservedContext)
{
   ArgumentsInfo list;
   // first pass : box an argument if required
   for (auto it = classScope.outers.start(); !it.eof(); ++it) {
      ObjectInfo arg = (*it).outerObject;

      arg = boxArgument(arg, false, false, false);
      switch (arg.kind) {
         case ObjectKind::Field:
         case ObjectKind::ReadOnlyField:
         case ObjectKind::Outer:
         case ObjectKind::OuterField:
         case ObjectKind::OuterSelf:
            arg = saveToTempLocal(arg);
            break;
         default:
            break;
      }

      list.add(arg);
   }

   writer->newNode(BuildKey::CreatingClass, classScope.info.fields.count());
   writer->appendNode(BuildKey::Type, nestedRef);
   writer->closeNode();

   if (classScope.outers.count() != classScope.info.fields.count()) {
      if (classScope.info.fields.count() != 0) {
         writer->appendNode(BuildKey::FillOp, classScope.info.fields.count());
      }
   }

   // second pass : fill members
   int argIndex = 0;
   preservedContext = 0;
   for (auto it = classScope.outers.start(); !it.eof(); ++it) {
      ObjectInfo source = (*it).outerObject;
      ObjectInfo arg = list[argIndex];

      auto fieldInfo = classScope.info.fields.get(it.key());

      switch (arg.kind) {
         case ObjectKind::SelfLocal:
         case ObjectKind::Local:
         case ObjectKind::TempLocal:
         case ObjectKind::Param:
            writer->appendNode(BuildKey::AssignLocalToStack, arg.reference);
            writer->appendNode(BuildKey::SetImmediateField, fieldInfo.offset);
            break;
         default:
            // NOTE : should never be hit
            assert(false);
            break;
      }

      if (scope.trackingClosureLocals) {
         if (arg.kind == ObjectKind::TempLocal) {
            // find the original variable
            auto key = scope.tempLocals.retrieve<ref_t>({}, arg.reference, [](ref_t reference, ObjectKey, ObjectInfo info)
               {
                  return info.reference == reference;
               });

            arg = { key.value1, arg.typeInfo, key.value2 };
         }

         // HOTFIX : tracking possible conflict with closure unwrapping
         bool needToBeTracked = (arg.kind == ObjectKind::Local || arg.kind == ObjectKind::LocalAddress);
         if (needToBeTracked) {
            ObjectKey key = { arg.kind, arg.reference };

            TrackingMode trackInfo = scope.trackingLocals.get(key).mode;
            if (((*it).updated && trackInfo != TrackingMode::None)
               || trackInfo == TrackingMode::Updated)
            {
               scope.unboxingConflictFound = true;
            }

            scope.trackingLocals.erase(key);
            scope.trackingLocals.add(key, { arg.typeInfo, (*it).updated ? TrackingMode::Updated : TrackingMode::Captched });
         }
      }

      if (updatedOuterArgs && (*it).updated) {
         if (!preservedContext) {
            updatedOuterArgs->add({ ObjectKind::ContextInfo });
            // reserve place for the context info
            preservedContext = updatedOuterArgs->count_pos();
            updatedOuterArgs->add({ });
         }

         updatedOuterArgs->add({ ObjectKind::MemberInfo, (*it).reference });
         updatedOuterArgs->add(source);
      }

      argIndex++;
   }
}

ObjectInfo Compiler::Expression :: compileNewArrayOp(SyntaxNode node, TypeInfo typeInfo, ref_t targetRef, ArgumentsInfo& arguments)
{
   ref_t sourceRef = compiler->resolveStrongType(scope, typeInfo);

   //if (!targetRef)
   //   targetRef = resolvePrimitiveReference(scope, source.type, source.element, false);

   ref_t argumentRefs[ARG_COUNT] = {};
   pos_t argLen = 0;
   for (pos_t i = 0; i < arguments.count(); i++) {
      argumentRefs[argLen++] = compiler->resolveStrongType(scope, arguments[i].typeInfo);
   }

   BuildKey operationKey = compiler->_logic->resolveNewOp(*scope.moduleScope, sourceRef, argumentRefs, argLen);
   if (operationKey == BuildKey::NewArrayOp) {
      auto sizeInfo = compiler->_logic->defineStructSize(*scope.moduleScope, sourceRef);

      if (targetRef) {
         auto conversionRoutine = compiler->_logic->retrieveConversionRoutine(compiler, *scope.moduleScope,
            targetRef, typeInfo, false, false);
         if (conversionRoutine.result == ConversionResult::BoxingRequired) {
            typeInfo = { targetRef };
         }
         else typeInfo = { sourceRef };
      }
      else typeInfo = { sourceRef };

      assert(arguments.count() == 1); // !! temporally - only one argument is supported

      writeObjectInfo(arguments[0], node);
      writer->appendNode(BuildKey::SavingInStack, 0);

      assert(!typeInfo.isPrimitive());

      writer->newNode(operationKey, typeInfo.typeRef);

      if (sizeInfo.size < 0)
         writer->appendNode(BuildKey::Size, sizeInfo.size);

      writer->closeNode();

      // fill the array
      if (!sizeInfo.size) {
         writer->appendNode(BuildKey::FillOp);
      }

      return { ObjectKind::Object, typeInfo, 0 };
   }

   scope.raiseError(errInvalidOperation, node);

   return {}; // !! temporal
}

ObjectInfo Compiler::Expression::convertObject(SyntaxNode node, ObjectInfo source,
   ref_t targetRef, bool dynamicRequired, bool withoutBoxing, bool nillable, bool directConversion)
{
   if (!compiler->_logic->isCompatible(*scope.moduleScope, { targetRef }, source.typeInfo, CompatibleMode::None)) {
      if (source.kind == ObjectKind::Default) {
         if (compiler->_logic->isEmbeddable(*scope.moduleScope, targetRef)) {
            ObjectInfo classSymbol = mapClassSymbol(scope, targetRef);

            ArgumentsInfo arguments;

            CheckMethodResult dummy = {};
            if (MessagingLogic::resolveCallType(*scope.moduleScope, classSymbol.typeInfo.typeRef, scope.moduleScope->buildins.constructor_message, dummy)
               && (dummy.visibility == Visibility::Public || (dummy.visibility == Visibility::Protected && isSelfCall(classSymbol))))
            {
               return compileNewOp(node, classSymbol, 0, arguments);
            }
            else {
               // BAD LUCK : Default property should be returned
               arguments.add(classSymbol);

               return compileWeakOperation(node, nullptr, 0, classSymbol,
                  arguments, scope.moduleScope->buildins.default_message, targetRef);
            }
         }
         else return { ObjectKind::Nil, { V_NIL } };
      }
      else if (source.kind == ObjectKind::SelfLocal) {
         ClassScope* classScope = Scope::getScope<ClassScope>(scope, Scope::ScopeLevel::Class);
         if (test(classScope->info.header.flags, elNestedClass)) {
            if (compiler->_logic->isCompatible(*scope.moduleScope, { targetRef }, { ((InlineClassScope*)classScope)->expectedRef }, CompatibleMode::None))
               return source;
         }
      }

      if (source.typeInfo.typeRef == V_WRAPPER || source.typeInfo.typeRef == V_OUTWRAPPER) {
         // unbox wrapper for the conversion
         source.typeInfo = { source.typeInfo.elementRef };
      }

      auto conversionRoutine = compiler->_logic->retrieveConversionRoutine(compiler, *scope.moduleScope,
         targetRef, source.typeInfo, directConversion, source.kind == ObjectKind::RefLocal);
      if (!withoutBoxing && conversionRoutine.result == ConversionResult::BoxingRequired) {
         // if it is implcitily compatible
         switch (source.kind) {
            case ObjectKind::TempLocalAddress:
            case ObjectKind::LocalAddress:
            case ObjectKind::IntLiteral:
            case ObjectKind::MssgLiteral:
            case ObjectKind::CharacterLiteral:
            case ObjectKind::RefLocal:
            case ObjectKind::ParamReference:
               source.typeInfo.typeRef = targetRef;
               break;
            case ObjectKind::SelfBoxableLocal:
            case ObjectKind::ParamAddress:
               if (source.mode == TargetMode::Conditional && source.typeInfo.typeRef != targetRef) {
                  source.mode = TargetMode::None;
                  source.typeInfo.typeRef = targetRef;

                  return source;
               }
               else source.typeInfo.typeRef = targetRef;
               break;
            default:
               if (source.kind == ObjectKind::SelfLocal && source.mode == TargetMode::ArrayContent) {
                  source.typeInfo.typeRef = targetRef;
                  source.kind = ObjectKind::SelfBoxableLocal;
               }
               else return boxArgument(source, false, true, false, targetRef);
         }
      }
      else if (conversionRoutine.result == ConversionResult::VariadicBoxingRequired) {
         switch (source.kind) {
            case ObjectKind::VArgParam:
               source.typeInfo.typeRef = targetRef;
               break;
            default:
               assert(false);
               break;
         }
      }
      else if (conversionRoutine.result == ConversionResult::Conversion) {
         if (!dynamicRequired && source.kind == ObjectKind::IntLiteral && compiler->_logic->isNumericType(*scope.moduleScope, targetRef)) {
            // HOTFIX : convert int literal in place
            source = convertIntLiteral(scope, node, source, targetRef);
         }
         else {
            ArgumentsInfo arguments;
            arguments.add(source);
            ref_t typeRef = compiler->resolveStrongType(scope, source.typeInfo);
            ref_t signRef = scope.module->mapSignature(&typeRef, 1, false);

            return compileNewOp(node, mapClassSymbol(scope, targetRef),
               signRef, arguments);
         }
      }
      else if (conversionRoutine.result == ConversionResult::DynamicConversion) {
         ArgumentsInfo arguments;
         arguments.add(source);

         return compileNewOp(node, mapClassSymbol(scope, targetRef),
            0, arguments);
      }
      else if (conversionRoutine.result == ConversionResult::NativeConversion) {
         if (source.kind == ObjectKind::IntLiteral && compiler->_logic->isNumericType(*scope.moduleScope, targetRef)) {
            // HOTFIX : convert int literal in place
            source = convertIntLiteral(scope, node, source, targetRef);
         }
         else source = compileNativeConversion(node, source, conversionRoutine.operationKey);
      }
      else if (source.kind == ObjectKind::VArgParam && source.mode == TargetMode::UnboxingVarArgument) {
         source.mode = TargetMode::UnboxingAndTypecastingVarArgument;
         source.typeInfo = { V_ARGARRAY, targetRef };

         return source;
      }
      else source = typecastObject(node, source, targetRef, nillable);
   }

   return source;
}

ObjectInfo Compiler::Expression::declareTempLocal(ref_t typeRef, bool dynamicOnly)
{
   SizeInfo sizeInfo = {};
   if (!dynamicOnly) {
      sizeInfo = compiler->_logic->defineStructSize(*scope.moduleScope, typeRef);
   }
   if (sizeInfo.size > 0) {
      ObjectInfo tempStruct = declareTempStructure(sizeInfo);
      tempStruct.typeInfo = { typeRef };

      return tempStruct;
   }
   else {
      int tempLocal = scope.newTempLocal();
      return { ObjectKind::TempLocal, { typeRef }, (ref_t)tempLocal };
   }
}

static inline bool isNillable(ObjectInfo obj)
{
   return obj.kind == ObjectKind::Nil || obj.typeInfo.nillable;
}

void Compiler::Expression :: handleNillableArguments(SyntaxNode node, ArgumentsInfo& arguments, int nillableArgs)
{
   bool warning = false;

   if (!compiler->checkNullableTypeFlag())
      return;

   CodeScope* codeScope = Scope::getScope<CodeScope>(scope, Scope::ScopeLevel::Code);

   // box the arguments if required
   int argMask = 1;
   unsigned int argCount = arguments.count_pos();
   for (unsigned int i = 1; i < argCount; i++) {
      decltype(auto) arg = arguments[i];
      if (isNillable(arg) && !test(nillableArgs, argMask)) {
         if (codeScope && codeScope->verifiedObjects.exist(arg)) {
            // validate if the target was checked as not nil - no need to warn
         }
         else {
            warning = true;
            break;
         }
      }

      argMask <<= 1;
   }

   if (warning) {
      //SyntaxNode messageNode = findMessageNode(node);

      scope.raiseWarning(WARNING_LEVEL_1, wrnNonNillableArgument, node);
   }
}

void Compiler::Expression :: handleUnsupportedMessageCall(SyntaxNode node, mssg_t message, ref_t targetRef, bool weakTarget, bool strongResolved)
{
   IdentifierString userFriendlyTypeName;
   defineUserFriendClassName(userFriendlyTypeName, targetRef, scope.module);

   bool strictTypeEnforcing = compiler->_strictTypeEnforcing && compiler->_logic->isClosedClass(*scope.moduleScope, targetRef);

   if (strongResolved) {
      if (getAction(message) == getAction(scope.moduleScope->buildins.constructor_message)) {
         scope.raiseError(errUnknownDefConstructor, node);
      }
      else scope.raiseError(errUnknownMethod, findMessageNode(node), *userFriendlyTypeName);
   }
   else {
      SyntaxNode messageNode = findMessageNode(node);
      if (weakTarget/* || ignoreWarning*/) {
         // ignore warning for super class / type-less one
      }
      else if (messageNode == SyntaxKey::None) {
         if (compiler->_verbose) {
            showContextInfo(message, targetRef, infoUnknownMessage);
         }

         if (node == SyntaxKey::Redirect) {
            IdentifierString messageName;
            ByteCodeUtil::resolveGenericMessageName(messageName, scope.module, message);

            // if it is a redirect operation
            if (strictTypeEnforcing) {
               scope.raiseError(errUnknownRedirectMethod, node, *messageName);
            }
            else scope.raiseWarning(WARNING_LEVEL_1, wrnUnknownRedirectMethod, node, *messageName);
         }
         else if ((message & PREFIX_MESSAGE_MASK) == CONVERSION_MESSAGE) {
            if (compiler->_strictTypeEnforcing && compiler->_logic->isClosedClass(*scope.moduleScope, targetRef)) {
               scope.raiseError(errUnknownTypecast, node);
            }
            else scope.raiseWarning(WARNING_LEVEL_1, wrnUnknownTypecast, node);
         }
         else if (message == scope.moduleScope->buildins.refer_message || message == scope.moduleScope->buildins.set_refer_message) {
            if (compiler->_strictTypeEnforcing && compiler->_logic->isClosedClass(*scope.moduleScope, targetRef)) {
               scope.raiseError(errUnsupportedOperator, node);
            }
            else scope.raiseWarning(WARNING_LEVEL_1, wrnUnsupportedOperator, node);
         }
         else if (strictTypeEnforcing) {
            scope.raiseError(errUnknownFunction, node);
         }
         else scope.raiseWarning(WARNING_LEVEL_1, wrnUnknownFunction, node);
      }
      else {
         if (compiler->_verbose) {
            IdentifierString messageName;
            ByteCodeUtil::resolveMessageName(messageName, scope.module, message);

            compiler->_errorProcessor->info(infoUnknownMessage, *messageName);

            if (targetRef)
               compiler->_errorProcessor->info(infoTargetClass, scope.module->resolveReference(targetRef));
         }

         if (strictTypeEnforcing) {
            scope.raiseError(errUnknownMethod, messageNode, *userFriendlyTypeName);
         }
         else scope.raiseWarning(WARNING_LEVEL_1, wrnUnknownMethod, messageNode, *userFriendlyTypeName);
      }
   }
}

void Compiler::Expression :: handleNillableMessageCall(SyntaxNode node, mssg_t message, ObjectInfo target)
{
   if (!compiler->checkNullableTypeFlag())
      return;

   CodeScope* codeScope = Scope::getScope<CodeScope>(scope, Scope::ScopeLevel::Code);
   if (codeScope && codeScope->verifiedObjects.exist(target)) {
      // validate if the target was checked as not nil - no need to warn
      return;
   }

   if (branchVerification && branchVerification->forTrueBranch()->exist(target))
      // if it is verified to be not nil in the expression - skip the warning
      return;

   if (compiler->_verbose) {
      ref_t targetRef = compiler->resolveStrongType(scope, target.typeInfo);

      showContextInfo(message, targetRef, infoMessageInfo);
   }

   scope.raiseWarning(WARNING_LEVEL_1, wrnNillableTarget, node);
}

void Compiler::Expression :: handleNillableReturn(SyntaxNode node, ObjectInfo target)
{
   if (!compiler->checkNullableTypeFlag())
      return;

   CodeScope* codeScope = Scope::getScope<CodeScope>(scope, Scope::ScopeLevel::Code);
   if (codeScope && codeScope->verifiedObjects.exist(target)) {
      // validate if the target was checked as not nil - no need to warn
      return;
   }

   scope.raiseWarning(WARNING_LEVEL_1, wrnReturningNillable, node);
}

void Compiler::Expression::handleNillableAssign(SyntaxNode node, ObjectInfo target)
{
   if (!compiler->checkNullableTypeFlag())
      return;

   CodeScope* codeScope = Scope::getScope<CodeScope>(scope, Scope::ScopeLevel::Code);
   if (codeScope && codeScope->verifiedObjects.exist(target)) {
      // validate if the target was checked as not nil - no need to warn
      return;
   }

   scope.raiseWarning(WARNING_LEVEL_1, wrnAssigningNillable, node);
}

void Compiler::Expression :: compileCallOperation(SyntaxNode node, ObjectInfo target, ref_t targetRef,
   BuildKey operation, mssg_t operationArg, bool indexedCallMode,
   bool targetOverridden)
{
   if (!targetOverridden) {
      writer->appendNode(BuildKey::Argument, 0);
   }
   else writeObjectInfo(target, node);

   writer->newNode(operation, operationArg);

   if (targetRef)
      writer->appendNode(BuildKey::Type, targetRef);
   if (indexedCallMode)
      writer->appendNode(BuildKey::IndexTableMode);

   writer->closeNode();
}

void Compiler::Expression :: freeVArgList(ObjectInfo lenLocal)
{
   writer->appendNode(BuildKey::LoadingIndex, lenLocal.argument);
   writer->appendNode(BuildKey::FreeVarStack);
}

void Compiler::Expression :: calculateMessage(ObjectInfo lenLocal, mssg_t message)
{
   writer->appendNode(BuildKey::LoadingIndex, lenLocal.argument);
   writer->appendNode(BuildKey::DefineMessage, message);
}

ObjectInfo Compiler::Expression :: compileIsOperation(SyntaxNode node)
{
   SyntaxNode lnode = node.firstChild();
   SyntaxNode rnode = lnode.nextNode();

   ObjectInfo loperand = compile(lnode, 0,
      EAttr::Parameter | EAttr::RetValExpected | EAttr::LookaheadExprMode);

   assert(rnode == SyntaxKey::IsOperand);

   TypeAttributes attributes = {};
   TypeInfo typeInfo = compiler->resolveTypeAttribute(scope, rnode.firstChild().firstChild(), attributes, TAttr::AllowRole);

   mssg_t typecastMssg = mapTypecasting(scope.module, compiler->resolveStrongType(scope, typeInfo));

   writeObjectInfo(loperand);

   writer->newNode(BuildKey::IsCondOp, typecastMssg);
   writer->appendNode(BuildKey::TrueConst, scope.moduleScope->branchingInfo.trueRef);
   writer->appendNode(BuildKey::FalseConst, scope.moduleScope->branchingInfo.falseRef);
   writer->closeNode();

   return { ObjectKind::Object, { V_FLAG }, 0 };
}

ObjectInfo Compiler::Expression::compileEvalOnlySpecialOperation(SyntaxNode node)
{
   Interpreter interpreter(scope.moduleScope, compiler->_logic);
   ObjectInfo evalRetVal = {};

   switch (node.key) {
      case SyntaxKey::ExprValOperation:
         evalRetVal = compiler->evalExprValueOperation(interpreter, scope, node, false);
         break;
      case SyntaxKey::SizeOperation:
         evalRetVal = compiler->evalSizeOperation(interpreter, scope, node, false);
         break;
      default:
         assert(false);
         break;
   }

   if (evalRetVal.kind != ObjectKind::Unknown) {
      return evalRetVal;
   }

   // NOTE : it must be only compile-time operation
   scope.raiseError(errInvalidOperation, node);

   return {};
}

ObjectInfo Compiler::Expression::compileOperation(SyntaxNode node, SyntaxNode rnode, int operatorId, TypeInfo expectedType)
{
   if (compiler->_evaluateOp) {
      Interpreter interpreter(scope.moduleScope, compiler->_logic);
      ObjectInfo evalRetVal = compiler->evalExpression(interpreter, scope, node.parentNode(), expectedType, true);
      if (evalRetVal.kind != ObjectKind::Unknown)
         return evalRetVal;
   }

   ObjectInfo     retVal;

   SyntaxNode lnode = node;
   SyntaxNode inode;

   if (operatorId == SET_INDEXER_OPERATOR_ID) {
      lnode = node.firstChild();
      inode = lnode.nextNode();
   }

   ObjectInfo loperand = compile(lnode, 0,
      EAttr::Parameter | EAttr::RetValExpected | EAttr::LookaheadExprMode);
   ObjectInfo roperand = {};

   ArgumentsInfo arguments;
   arguments.add(loperand);

   // HOTFIX : typecast the right-hand expression if required
   if (rnode != SyntaxKey::None) {
      ref_t rTargetRef = 0;
      if (operatorId == SET_OPERATOR_ID)
         rTargetRef = compiler->retrieveType(scope, loperand);

      roperand = compile(rnode, rTargetRef,
         EAttr::Parameter | EAttr::RetValExpected | EAttr::LookaheadExprMode);

      arguments.add(roperand);
   }

   if (inode != SyntaxKey::None) {
      arguments.add(compile(inode, 0,
         EAttr::Parameter | EAttr::RetValExpected | EAttr::LookaheadExprMode));
   }

   return compileOperation(node, arguments, operatorId, expectedType);
}

ObjectInfo Compiler::Expression::compileAssigning(SyntaxNode loperand, SyntaxNode roperand, ExpressionAttribute mode)
{
   ObjectInfo target = loperand == SyntaxKey::ExprValOperation ? compiler->mapExprValue(scope, loperand, mode) : compiler->mapObject(scope, loperand, mode);
   if (target.kind == ObjectKind::Unknown)
      scope.raiseError(errUnknownObject, loperand.lastChild(SyntaxKey::TerminalMask));

   // NOTE : out variable cannot be assigned
   if (target.kind == ObjectKind::LocalAddress && target.typeInfo.typeRef == V_OUTWRAPPER)
      scope.raiseError(errInvalidOperation, loperand);

   ObjectInfo exprVal = {};

   EAttr exprMode = EAttr::RetValExpected;
   if (target.typeInfo.constant)
      exprMode = exprMode| EAttr::ConstantExpr;

   // HOTFIX : allow to assign ref argument in place
   ref_t targetRef = (target.kind == ObjectKind::LocalAddress && target.typeInfo.typeRef == V_WRAPPER)
      ? target.typeInfo.elementRef : compiler->resolveStrongType(scope, target.typeInfo);
   if (targetRef == V_AUTO) {
      // support auto attribute
      exprVal = compile(roperand, 0, exprMode);

      if (resolveAutoType(exprVal, target)) {
         targetRef = compiler->resolveStrongType(scope, exprVal.typeInfo);
         target.typeInfo.typeRef = targetRef;
      }
      else scope.raiseError(errInvalidOperation, roperand.parentNode());
   }
   else exprVal = compile(roperand, { targetRef, 0, target.typeInfo.nillable }, exprMode);

   if (target.kind == ObjectKind::Shortcut) {
      CodeScope* codeScope = Scope::getScope<CodeScope>(scope, Scope::ScopeLevel::Code);
      assert(codeScope != nullptr);

      if (!isSingleObject(exprVal.kind)) {
         // HOTFIX : the temporal variable must be presaved
         ObjectInfo tempLocal = declareTempLocal(compiler->resolveStrongType(scope, exprVal.typeInfo));
         scope.syncStack();
         int temp1, temp2;
         scope.commitTempStack(temp1, temp2);

         codeScope->mapShortcut(target.reference, tempLocal);

         target = tempLocal;
      }
      else {
         codeScope->mapShortcut(target.reference, exprVal);

         return exprVal;
      }
   }

   // HOTFIX : if the expression result must be unboxed - do it before the operation
   if (exprVal.kind == ObjectKind::TempLocal && isUnboxingRequiredForTempLocal(exprVal)) {
      unboxArguments({}, EAttrs::test(mode, EAttr::Root));
   }

   bool nillableOp = false;
   if (!compileAssigningOp(target, exprVal, nillableOp)) {
      switch (target.kind) {
         case ObjectKind::ReadOnlyField:
         case ObjectKind::ReadOnlyFieldAddress:
            scope.raiseError(errAssigningRealOnly, loperand.parentNode());
            break;
         default:
            scope.raiseError(errInvalidOperation, loperand.parentNode());
            break;
      }
   }

   if (nillableOp && target.typeInfo.typeRef)
      handleNillableAssign(roperand, exprVal);

   if (target == exprVal)
      scope.raiseError(errAssigningToSelf, loperand.lastChild(SyntaxKey::TerminalMask));

   target.typeInfo.nillable = nillableOp;

   return target;
}

bool Compiler::Expression::writeObjectInfo(ObjectInfo info, bool allowMeta)
{
   switch (info.kind) {
      case ObjectKind::IntLiteral:
         writer->newNode(BuildKey::IntLiteral, info.reference);
         writer->appendNode(BuildKey::Value, info.extra);
         writer->closeNode();
         break;
      case ObjectKind::Float64Literal:
         writer->appendNode(BuildKey::RealLiteral, info.reference);
         break;
      case ObjectKind::Float32Literal:
         writer->appendNode(BuildKey::FloatLiteral, info.reference);
         break;
      case ObjectKind::LongLiteral:
         writer->appendNode(BuildKey::LongLiteral, info.reference);
         break;
      case ObjectKind::StringLiteral:
         writer->appendNode(BuildKey::StringLiteral, info.reference);
         break;
      case ObjectKind::WideStringLiteral:
         writer->appendNode(BuildKey::WideStringLiteral, info.reference);
         break;
      case ObjectKind::CharacterLiteral:
         writer->appendNode(BuildKey::CharLiteral, info.reference);
         break;
      case ObjectKind::MssgLiteral:
         writer->appendNode(BuildKey::MssgLiteral, info.reference);
         break;
      case ObjectKind::MssgNameLiteral:
         writer->appendNode(BuildKey::MssgNameLiteral, info.reference);
         break;
      case ObjectKind::PropertyNameLiteral:
         writer->appendNode(BuildKey::PropNameLiteral, info.reference);
         break;
      case ObjectKind::ExtMssgLiteral:
         writer->appendNode(BuildKey::ExtMssgLiteral, info.reference);
         break;
         //case ObjectKind::MetaDictionary:
      //   writer.appendNode(BuildKey::MetaDictionary, info.reference);
      //   break;
      //case ObjectKind::MetaArray:
      //   writer.appendNode(BuildKey::MetaArray, info.reference);
      //   break;
      case ObjectKind::Nil:
         writer->appendNode(BuildKey::NilReference, 0);
         break;
      case ObjectKind::Terminator:
         writer->appendNode(BuildKey::TerminatorReference, 0);
         break;
      case ObjectKind::Symbol:
         writer->appendNode(BuildKey::SymbolCall, info.reference);
         break;
      case ObjectKind::Extension:
      case ObjectKind::Class:
      case ObjectKind::ClassSelf:
      case ObjectKind::Singleton:
      case ObjectKind::ConstantRole:
         if (!info.reference) {
            if (info.typeInfo.typeRef == V_FLAG) {
               info.reference = info.extra == -1 ? scope.moduleScope->branchingInfo.trueRef : scope.moduleScope->branchingInfo.falseRef;
            }
            else assert(false);
         }
         writer->appendNode(BuildKey::ClassReference, info.reference);
         break;
      case ObjectKind::Constant:
         writer->appendNode(BuildKey::ConstantReference, info.reference);
         break;
      case ObjectKind::ConstArray:
         writer->appendNode(BuildKey::ConstArrayReference, info.reference);
         break;
      case ObjectKind::Param:
      case ObjectKind::SelfLocal:
      case ObjectKind::SuperLocal:
      case ObjectKind::ReadOnlySelfLocal:
      case ObjectKind::Local:
      case ObjectKind::TempLocal:
      case ObjectKind::ParamAddress:
      case ObjectKind::ParamReference:
      case ObjectKind::SelfBoxableLocal:
      case ObjectKind::ByRefParamAddress:
      case ObjectKind::OutParamAddress:
      case ObjectKind::ConstructorSelf:
         writer->appendNode(BuildKey::Local, info.reference);
         break;
      case ObjectKind::LocalField:
         writer->appendNode(BuildKey::Local, info.reference);
         writer->appendNode(BuildKey::Field, info.extra);
         break;
      case ObjectKind::VArgParam:
         writer->appendNode(BuildKey::LocalReference, info.reference);
         break;
      case ObjectKind::LocalReference:
         writer->appendNode(BuildKey::LocalReference, info.reference);
         break;
      case ObjectKind::LocalAddress:
      case ObjectKind::TempLocalAddress:
         writer->appendNode(BuildKey::LocalAddress, info.reference);
         break;
      case ObjectKind::ReadOnlyField:
      case ObjectKind::Field:
      case ObjectKind::Outer:
      case ObjectKind::OuterSelf:
         writeObjectInfo(scope.mapSelf());
         writer->appendNode(BuildKey::Field, info.reference);
         break;
      case ObjectKind::OuterField:
         writeObjectInfo(scope.mapSelf());
         writer->appendNode(BuildKey::Field, info.reference);
         writer->appendNode(BuildKey::Field, info.extra);
         break;
      case ObjectKind::StaticConstField:
         if (scope.isSealed(false) && !scope.isExtension(false)) {
            writer->appendNode(BuildKey::ClassReference, scope.getClassRef(false));
         }
         else {
            writeObjectInfo(scope.mapSelf());
            writer->appendNode(BuildKey::ClassOp, CLASS_OPERATOR_ID);
         }
         writer->appendNode(BuildKey::Field, info.reference);
         break;
      case ObjectKind::ClassStaticConstField:
         writeObjectInfo(scope.mapSelf());
         writer->appendNode(BuildKey::Field, info.reference);
         break;
      case ObjectKind::StaticField:
         writer->appendNode(BuildKey::StaticVar, info.reference);
         break;
      case ObjectKind::StaticThreadField:
         writer->appendNode(BuildKey::ThreadVar, info.reference);
         break;
      case ObjectKind::ByRefParam:
      case ObjectKind::OutParam:
         writeObjectInfo({ ObjectKind::Param, info.typeInfo, info.reference });
         writer->appendNode(BuildKey::Field);
         break;
      case ObjectKind::ClassConstant:
         if (info.reference == INVALID_REF)
            throw InternalError(errFatalError);

         writer->appendNode(BuildKey::ConstantReference, info.reference);
         break;
      case ObjectKind::DistributedTypeList:
         if (allowMeta) {
            writer->appendNode(BuildKey::DistributedTypeList, info.reference);
         }
         else return false;
         break;
      case ObjectKind::Object:
         break;
      case ObjectKind::InternalCallback:
         writer->appendNode(BuildKey::ProcedureReference, info.reference);
         break;
      case ObjectKind::ExternalVar:
         writer->appendNode(BuildKey::ExternalVarReference, info.reference);
         break;
      default:
         return false;
   }

   return true;
}

ObjectInfo Compiler::Expression :: boxArgumentLocally(ObjectInfo info,
   bool stackSafe, bool forced)
{
   switch (info.kind) {
      case ObjectKind::Field:
      case ObjectKind::Outer:
      case ObjectKind::OuterField:
      case ObjectKind::StaticField:
      case ObjectKind::StaticThreadField:
         if (forced) {
            return boxLocally(info, stackSafe, false);
         }
         return info;
      case ObjectKind::ReadOnlyFieldAddress:
      case ObjectKind::FieldAddress:
         if (info.argument == 0 && !forced) {
            ObjectInfo retVal = scope.mapSelf();
            // HOTFIX : no conditional boxing in this case
            if (retVal.mode == TargetMode::Conditional)
               retVal.mode = TargetMode::None;

            retVal.typeInfo = info.typeInfo;

            return retVal;
         }
         else return boxLocally(info, stackSafe, compiler->_logic->isReadOnly(*scope.moduleScope, info.typeInfo.typeRef) && !forced);
      case ObjectKind::StaticConstField:
      case ObjectKind::ClassStaticConstField:
         if (info.mode == TargetMode::BoxingPtr) {
            return boxPtrLocally(info);
         }
         else return info;
      case ObjectKind::EncapseField:
      case ObjectKind::EncapseFieldAddress:
         return boxEncapseField(info, stackSafe && !forced);
      default:
         return info;
   }
}

void Compiler::Expression :: unboxArgument(ObjectKey key, ObjectInfo temp)
{
   bool dummy = false;

   // unbox the temporal variable
   if (temp.mode == TargetMode::LocalUnboxingRequired || temp.mode == TargetMode::LocalAddressUnboxingRequired) {
      unboxArgumentLocaly(temp, key);
   }
   else if (temp.mode == TargetMode::RefUnboxingRequired) {
      if (temp.kind == ObjectKind::LocalReference) {
         temp.kind = ObjectKind::Local;

         compileAssigningOp({ ObjectKind::Local, temp.typeInfo, key.value2 }, temp, dummy);
      }
      else {
         writeObjectInfo(temp);
         writer->appendNode(BuildKey::Field);
         compileAssigningOp(
            { ObjectKind::Local, temp.typeInfo, key.value2 },
            { ObjectKind::Object, temp.typeInfo, 0 }, dummy);
      }
   }
   else if (key.value1 == ObjectKind::RefLocal) {
      writeObjectInfo(temp);
      writer->appendNode(BuildKey::Field);
      compileAssigningOp(
         { ObjectKind::Local, temp.typeInfo, key.value2 },
         { ObjectKind::Object, temp.typeInfo, 0 }, dummy);
   }
   else if (key.value1 == ObjectKind::FieldAddress) {
      unboxArgumentLocaly(temp, key);
   }
   else if (temp.mode == TargetMode::ConditionalUnboxingRequired) {
      writeObjectInfo({ key.value1, temp.typeInfo, key.value2 });
      writer->newNode(BuildKey::StackCondOp);
      compileAssigningOp({ key.value1, temp.typeInfo, key.value2 }, temp, dummy);
      writer->closeNode();
   }
   else compileAssigningOp({ key.value1, temp.typeInfo, key.value2 }, temp, dummy);
}

void Compiler::Expression :: unboxRetVal(ObjectInfo retVal)
{
   // find the original variable
   auto key = scope.tempLocals.retrieve<ref_t>({}, retVal.reference, [](ref_t reference, ObjectKey key, ObjectInfo)
      {
         return key.value2 == reference;
      });

   if (key.value1 != ObjectKind::Unknown) {
      ObjectInfo temp = scope.tempLocals.get(key);
      if (isUnboxingRequired(temp.mode))
         unboxArgument(key, temp);
   }
}

ObjectInfo Compiler::Expression :: unboxArguments(ObjectInfo retVal, bool clearInfo)
{
   // unbox the arguments if required
   bool resultSaved = false;
   bool dummy = false;
   for (auto it = scope.tempLocals.start(); !it.eof(); ++it) {
      ObjectInfo temp = *it;
      if (isUnboxingRequired(temp.mode)) {
         if (!resultSaved && retVal.kind != ObjectKind::Unknown) {
            // presave the result
            ObjectInfo tempResult = declareTempLocal(retVal.typeInfo.typeRef, false);
            compileAssigningOp(tempResult, retVal, dummy);
            retVal = tempResult;

            resultSaved = true;
         }

         unboxArgument(it.key(), temp);
      }
   }

   if (updatedOuterArgs) {
      if (updatedOuterArgs->count() > 0) {
         if (!resultSaved && retVal.kind != ObjectKind::Unknown) {
            // presave the result
            ObjectInfo tempResult = declareTempLocal(retVal.typeInfo.typeRef, false);
            compileAssigningOp(tempResult, retVal, dummy);
            retVal = tempResult;

            resultSaved = true;
         }
      }

      unboxOuterArgs();

      if (clearInfo)
         updatedOuterArgs->clear();
   }

   if (clearInfo)
      scope.tempLocals.clear();

   return retVal;
}

ObjectInfo Compiler::Expression :: compileWeakOperation(SyntaxNode node, ref_t* arguments, pos_t argLen,
   ObjectInfo& loperand, ArgumentsInfo& messageArguments, mssg_t message, TypeInfo expectedType)
{
   ObjectInfo retVal = {};

   // resolving a message signature (excluding a target)
   bool weakSignature = false;
   for (pos_t i = 1; i < argLen; i++) {
      if (!arguments[i]) {
         weakSignature = true;
         break;
      }
      else if (isPrimitiveRef(arguments[i])) {
         arguments[i - 1] = compiler->resolvePrimitiveType(*scope.moduleScope, { arguments[i] }, false);
      }
      else arguments[i - 1] = arguments[i];
   }

   MessageCallOp callOp(this, node, loperand, false, false);
   callOp.initOp(message, EAttr::NoExtension, (!weakSignature && argLen > 1) ? scope.module->mapSignature(arguments, argLen - 1, false) : 0);

   auto byRefResolution = callOp.resolveByRefHandler(expectedType);
   if (byRefResolution.resolved && checkValidity(loperand, byRefResolution, false)) {
      ObjectInfo tempRetVal = declareTempLocal(expectedType.typeRef, false);

      addOutRetVal(messageArguments, tempRetVal);
      // adding mark for optimization routine
      if (tempRetVal.kind == ObjectKind::TempLocalAddress)
         writer->appendNode(BuildKey::ByRefOpMark, tempRetVal.argument);

      callOp.compile(byRefResolution, messageArguments, EAttr::None);

      retVal = tempRetVal;
   }
   else retVal = callOp.compile({ callOp.getOpMessageId() }, messageArguments, EAttr::NoExtension | EAttr::CheckShortCircle);

   return retVal;
}

bool Compiler::Expression::compileAssigningOp(ObjectInfo target, ObjectInfo exprVal, bool& nillableOp)
{
   BuildKey operationType = BuildKey::None;
   int operand = 0;

   int  size = 0;
   bool stackSafe = false;
   bool fieldMode = false;
   bool fieldFieldMode = false;
   bool localFieldMode = false;
   bool accMode = false;
   bool lenRequired = false;
   bool localTarget = false;

   switch (target.kind) {
      case ObjectKind::Local:
      case ObjectKind::TempLocal:
         scope.markAsAssigned(target);
         operationType = BuildKey::Assigning;
         operand = target.reference;
         localTarget = true;
         break;
      case ObjectKind::ByRefParam:
         operationType = BuildKey::RefParamAssigning;
         operand = target.reference;
         break;
      case ObjectKind::OutParam:
         scope.markAsAssigned(target);
         operationType = BuildKey::RefParamAssigning;
         operand = target.reference;
         break;
      case ObjectKind::SelfBoxableLocal:
      case ObjectKind::ParamAddress:
         accMode = true;
         operationType = BuildKey::CopyingToAcc;
         operand = target.reference;
         size = compiler->_logic->defineStructSize(*scope.moduleScope, target.typeInfo.typeRef).size;
         stackSafe = true;
         break;
      case ObjectKind::TempLocalAddress:
      case ObjectKind::LocalAddress:
         scope.markAsAssigned(target);
         if (target.typeInfo.typeRef == V_WRAPPER) {
            size = compiler->_logic->defineStructSize(*scope.moduleScope, target.typeInfo.elementRef).size;
         }
         else size = compiler->_logic->defineStructSize(*scope.moduleScope, target.typeInfo.typeRef).size;
         if (size > 0) {
            operationType = BuildKey::Copying;
            operand = target.reference;
            localTarget = true;
         }
         else {
            lenRequired = true;
            accMode = true;
            operationType = BuildKey::CopyingArr;
            size = -size;
         }
         stackSafe = true;
         break;
      case ObjectKind::Field:
         scope.markAsAssigned(target);
         operationType = BuildKey::FieldAssigning;
         operand = target.reference;
         fieldMode = true;
         break;
      case ObjectKind::OuterField:
         if (target.mode == TargetMode::RefUnboxingRequired) {
            InlineClassScope* closure = Scope::getScope<InlineClassScope>(scope, Scope::ScopeLevel::Class);
            if (!closure->markAsPresaved(target))
               return false;
         }
         else scope.markAsAssigned(target);
         operationType = BuildKey::FieldAssigning;
         operand = target.extra;
         fieldFieldMode = fieldMode = true;
         break;
      case ObjectKind::StaticField:
         scope.markAsAssigned(target);
         operationType = BuildKey::StaticAssigning;
         operand = target.reference;
         break;
      case ObjectKind::StaticThreadField:
         scope.markAsAssigned(target);
         operationType = BuildKey::ThreadVarAssigning;
         operand = target.reference;
         break;
      case ObjectKind::FieldAddress:
         scope.markAsAssigned(target);
         fieldMode = true;
         if (target.reference) {
            operationType = BuildKey::CopyingToAccField;
            operand = target.reference;
         }
         else operationType = BuildKey::CopyingToAccExact;
         operand = target.reference;
         size = compiler->_logic->defineStructSize(*scope.moduleScope, target.typeInfo.typeRef).size;
         if (size < 0) {
            size = target.extra;
         }
         stackSafe = true;

         assert(size > 0);

         break;
      case ObjectKind::OutParamAddress:
         scope.markAsAssigned(target);
      case ObjectKind::ByRefParamAddress:
      {
         ref_t targetRef = compiler->resolveStrongType(scope, target.typeInfo);
         size = compiler->_logic->defineStructSize(*scope.moduleScope, targetRef).size;
         if (size > 0) {
            stackSafe = true;
            operationType = BuildKey::CopyingToAcc;
            operand = target.reference;
            accMode = true;
         }
         else assert(false); // !! temporally

         break;
      }
      case ObjectKind::Outer:
      {
         InlineClassScope* closure = Scope::getScope<InlineClassScope>(scope, Scope::ScopeLevel::Class);
         if (/*!method->subCodeMode || */!closure->markAsPresaved(target))
            return false;

         if (target.mode == TargetMode::LocalAddressUnboxingRequired) {
            fieldFieldMode = true;
            operationType = BuildKey::CopyingToAcc;
            size = compiler->_logic->defineStructSize(*scope.moduleScope, target.typeInfo.typeRef).size;
            operand = 0;
         }
         else {
            operationType = BuildKey::FieldAssigning;
            operand = target.reference;
         }         
         fieldMode = true;

         break;
      }
      case ObjectKind::LocalField:
         localFieldMode = true;
         operationType = BuildKey::FieldAssigning;
         operand = target.extra;

         break;
      case ObjectKind::EncapseFieldAddress:
         accMode = true;
         if (target.reference) {
            operationType = BuildKey::CopyingToAccField;
            operand = target.reference;
         }
         else operationType = BuildKey::CopyingToAccExact;
         size = compiler->_logic->defineStructSize(*scope.moduleScope, target.typeInfo.typeRef).size;
         target = defineEncapseSource(target);
         stackSafe = true;
         break;
      case ObjectKind::EncapseField:
         accMode = true;
         operationType = BuildKey::FieldAssigning;
         operand = target.reference;
         target = defineEncapseSource(target);
         break;
      default:
         return false;
   }

   if (localTarget && (exprVal.kind == ObjectKind::EncapseField || exprVal.kind == ObjectKind::EncapseFieldAddress)) {
      ObjectInfo encapseSource = defineEncapseSource(exprVal);
      if (encapseSource.kind == ObjectKind::Unknown)
         return false;

      if (exprVal.kind == ObjectKind::EncapseFieldAddress) {
         switch (size) {
            case 4:
               writeObjectInfo(encapseSource);
               writer->appendNode(BuildKey::LoadingAccToIndex);
               writeObjectInfo(target);
               operationType = BuildKey::SavingIndexToAcc;
               break;
            case 8:
               writeObjectInfo(encapseSource);
               writer->appendNode(BuildKey::LoadingAccToLongIndex);
               writeObjectInfo(target);
               operationType = BuildKey::SavingLongIndexToAcc;
               break;
            default:
               if (size > 0) {
                  writeObjectInfo(target);
                  writer->appendNode(BuildKey::SavingInStack, 0);
                  writeObjectInfo(encapseSource);
                  operationType = BuildKey::CopyingAccField;
                  operand = exprVal.argument;
               }
               else writeObjectInfo(boxArgument(encapseSource, false, true, false));
               break;
         }
      }
      else if (size > 0) {
         operationType = BuildKey::CopyingAccField;
         operand = exprVal.argument;
         writeObjectInfo(target);
         writer->appendNode(BuildKey::SavingInStack, 0);
         writeObjectInfo(encapseSource);
         writer->appendNode(BuildKey::Field, exprVal.reference);
      }
      else {
         writeObjectInfo(encapseSource);
         writer->appendNode(BuildKey::Field, exprVal.reference);
      }
   }
   else if (!writeObjectInfo(boxArgument(exprVal, stackSafe, true, false)))
      return false;

   if (fieldMode) {
      writer->appendNode(BuildKey::SavingInStack, 0);
      writeObjectInfo(scope.mapSelf());
      if (fieldFieldMode)
         writer->appendNode(BuildKey::Field, target.reference);
   }
   else if (accMode) {
      if (lenRequired)
         writer->appendNode(BuildKey::LoadingBinaryLen, size);

      writer->appendNode(BuildKey::SavingInStack, 0);
      writeObjectInfo(target);
   }
   else if (localFieldMode) {
      writer->appendNode(BuildKey::SavingInStack, 0);
      writeObjectInfo({ ObjectKind::Local, target.reference });
   }

   writer->newNode(operationType, operand);
   if (size != 0) {
      writer->appendNode(BuildKey::Size, size);

      // HOTFIX : nil cannot be assigned to a struct
      if (exprVal.kind == ObjectKind::Nil)
         return false;

      // warn if nillable argument is used
      if (exprVal.typeInfo.nillable)
         nillableOp = true;
   }
   else if (exprVal.typeInfo.nillable)
      nillableOp = !target.typeInfo.nillable;

   writer->closeNode();

   return true;
}

ObjectInfo Compiler::Expression :: compileBranchingOperation(SyntaxNode node, ObjectInfo loperand, SyntaxNode rnode,
   SyntaxNode r2node, int operatorId, bool retValExpected, bool withoutDebugInfo)
{
   ObjectInfo retVal = {};
   BuildKey   op = BuildKey::None;

   ObjectInfo roperand = {};
   ObjectInfo roperand2 = {};
   if (rnode.existChild(SyntaxKey::ClosureBlock)) {
      rnode = rnode.findChild(SyntaxKey::ClosureBlock);

      roperand = { ObjectKind::Closure, { V_CLOSURE }, 0 };
   }
   else if (rnode == SyntaxKey::ClosureBlock) {
      roperand = { ObjectKind::Closure, { V_CLOSURE }, 0 };
   }
   else roperand = { ObjectKind::Object, { V_OBJECT }, 0 };

   if (r2node.existChild(SyntaxKey::ClosureBlock)) {
      r2node = r2node.findChild(SyntaxKey::ClosureBlock);

      roperand2 = { ObjectKind::Closure, { V_CLOSURE }, 0 };
   }
   else if (r2node != SyntaxKey::None)
      roperand2 = { ObjectKind::Object, { V_OBJECT }, 0 };

   size_t     argLen = 2;
   ref_t      arguments[3] = {};
   arguments[0] = compiler->retrieveType(scope, loperand);
   arguments[1] = compiler->retrieveType(scope, roperand);

   if (r2node != SyntaxKey::None) {
      argLen++;
      arguments[2] = compiler->retrieveType(scope, roperand2);
   }

   ref_t outputRef = 0;
   op = compiler->_logic->resolveOp(*scope.moduleScope, operatorId, false, arguments, argLen, outputRef);

   if (op != BuildKey::None) {
      if (hasToBePresaved(loperand)) {
         loperand = unboxArguments(loperand, true);
      }
      else unboxArguments({}, true);

      writeObjectInfo(loperand);

      if (branchVerification && operatorId == ELSE_OPERATOR_ID)
         branchVerification->inverted = true;

      writer->newNode(op, operatorId);
      writer->appendNode(BuildKey::Const, scope.moduleScope->branchingInfo.trueRef);

      if (retValExpected && argLen == 3 && (roperand.kind == ObjectKind::Object) && (roperand2.kind == ObjectKind::Object)) {
         BuildNode opNode = writer->CurrentNode();
         retVal = compileTernaryOperands(rnode, r2node, opNode, withoutDebugInfo);
      }
      else retVal = compileBranchingOperands(rnode, r2node, retValExpected, withoutDebugInfo);
   }
   else {
      MessageCallOp callOp(this, node, loperand, false, false);

      if (rnode != SyntaxKey::ClosureBlock && r2node != SyntaxKey::None) {
         callOp.initOp(scope.moduleScope->buildins.iif_message, EAttr::None);

         roperand = compile(rnode, 0, EAttr::Parameter);
         roperand2 = compile(r2node, 0, EAttr::Parameter);
      }
      else {
         callOp.initOp(compiler->resolveOperatorMessage(scope.moduleScope, operatorId), EAttr::None);
         assert(callOp.getOpMessageId());

         // HOTFIX : to deal with conflicting unboxing captured locals
         scope.trackingClosureLocals = true;
         BuildNode lastNode = writer->CurrentNode().lastChild();

         roperand = compileClosure(rnode, 0, EAttr::None);
         roperand2 = compileClosure(r2node, 0, EAttr::None);

         scope.trackingClosureLocals = false;
         if (scope.unboxingConflictFound) {
            // bad luck, we have to rollback the latest changes and compile them again
            lastNode = lastNode.nextNode();
            while (lastNode != BuildKey::None) {
               lastNode.setKey(BuildKey::Idle);

               lastNode = lastNode.nextNode();
            }

            prepareConflictResolution();
            updatedOuterArgs->clear();

            roperand = compileClosure(rnode, 0, EAttr::None);
            roperand2 = compileClosure(r2node, 0, EAttr::None);

            scope.unboxingConflictFound = false;
         }
      }

      ArgumentsInfo messageArguments;
      messageArguments.add(loperand);
      messageArguments.add(roperand);
      if (r2node != SyntaxKey::None) {
         messageArguments.add(roperand2);
      }

      callOp.setImplicitSignature(scope.module->mapSignature(arguments, argLen, false));

      retVal = callOp.compile(callOp.getOpMessageId(), messageArguments, EAttr::NoExtension);
   }

   return retVal;
}

ObjectInfo Compiler::Expression::compileBranchingOperands(SyntaxNode rnode, SyntaxNode r2node, bool retValExpected, bool withoutDebugInfo)
{
   CodeScope* codeScope = Scope::getScope<CodeScope>(scope, Scope::ScopeLevel::Code);

   writer->newNode(BuildKey::Tape);

   ObjectInfo subRetCode = {};
   bool oldWithRet = codeScope->withRetStatement;
   EAttr mode = retValExpected ? EAttr::RetValExpected : EAttr::None;
   if (rnode == SyntaxKey::ClosureBlock) {
      if (withoutDebugInfo)
         mode = mode | EAttr::NoDebugInfo;

      codeScope->withRetStatement = false;

      subRetCode = compileSubCode(rnode.firstChild(), mode, false, branchVerification ? branchVerification->forTrueBranch() : nullptr);
   }
   else subRetCode = compile(rnode, 0, mode);

   if (retValExpected) {
      writeObjectInfo(subRetCode);
   }
   writer->closeNode();

   TypeInfo retType = {};
   if (r2node != SyntaxKey::None) {
      // NOTE : it should immediately follow if-block
      writer->newNode(BuildKey::Tape);
      ObjectInfo elseSubRetCode = {};
      if (r2node == SyntaxKey::ClosureBlock) {
         bool withRet = codeScope->withRetStatement;
         codeScope->withRetStatement = false;

         if (withoutDebugInfo)
            mode = mode | EAttr::NoDebugInfo;

         elseSubRetCode = compileSubCode(r2node.firstChild(), mode, false, branchVerification ? branchVerification->forFalseBranch() : nullptr);

         if (!withRet || !codeScope->withRetStatement) {
            codeScope->withRetStatement = oldWithRet;
         }
      }
      else elseSubRetCode = compile(r2node, 0, mode);

      if (retValExpected) {
         writeObjectInfo(elseSubRetCode, r2node);

         if (subRetCode.typeInfo == elseSubRetCode.typeInfo)
            retType = subRetCode.typeInfo;
      }
      writer->closeNode();
   }
   else {
      codeScope->withRetStatement = oldWithRet;
      if (retValExpected)
         retType = subRetCode.typeInfo;
   }

   writer->closeNode();

   ObjectInfo retVal = {};
   if (retValExpected) {
      retVal = { ObjectKind::Object, retType, 0 };
   }

   return retVal;
}

ObjectInfo Compiler::Expression::compileTernaryOperands(SyntaxNode rnode, SyntaxNode r2node, BuildNode& opNode, bool withoutDebugInfo)
{
   writer->newNode(BuildKey::Tape);

   EAttr mode = (withoutDebugInfo ? EAttr::NoDebugInfo : EAttr::None) | EAttr::RetValExpected;

   ObjectInfo lexpr = compile(rnode, 0, mode);

   writeObjectInfo(lexpr);

   writer->closeNode();

   TypeInfo retType = {};

   // NOTE : it should immediately follow if-block
   writer->newNode(BuildKey::Tape);
   ObjectInfo rexpr = compile(r2node, 0, mode);

   writeObjectInfo(rexpr, r2node);

   if (lexpr.typeInfo == rexpr.typeInfo)
      retType = rexpr.typeInfo;

   writer->closeNode();

   if (isSingleObject(lexpr.kind) && isSingleObject(rexpr.kind)) {
      opNode.setKey(BuildKey::TernaryOp);
   }

   writer->closeNode();

   return { ObjectKind::Object, retType, 0 };
}

ObjectInfo Compiler::Expression::compileMessageOperationR(ObjectInfo target, SyntaxNode messageNode, bool propertyMode)
{
   ArgumentsInfo arguments;

   switch (target.mode) {
      case TargetMode::Casting:
      {
         ArgumentListType argListType = ArgumentListType::Normal;
         compileMessageArguments(messageNode, arguments, 0, EAttr::NoPrimitives, argListType, 0);
         if (arguments.count() == 1 && argListType != ArgumentListType::SpreadingArgList) {
            ref_t targetRef = compiler->resolveStrongType(scope, target.typeInfo);

            if (argListType == ArgumentListType::VariadicArgList) {
               arguments[0].mode = TargetMode::UnboxingAndTypecastingVarArgument;
               arguments[0].typeInfo = { V_ARGARRAY, targetRef };

               return arguments[0];
            }
            else return convertObject(messageNode, arguments[0], targetRef, false, true, false, arguments[0].mode == TargetMode::Weak);
         }
         else scope.raiseError(errInvalidOperation, messageNode);
         break;
      }
      default:
      {
         // NOTE : the operation target shouldn't be a primitive type
         ObjectInfo source = validateObject(messageNode, target, 0, true, true, false, false);

         return compileMessageOperationR(messageNode, messageNode, source, arguments, 0,
            propertyMode, false, false, EAttr::None);
      }
   }

   return {};
}

ObjectInfo Compiler::Expression::declareTempStructure(SizeInfo sizeInfo)
{
   if (sizeInfo.size <= 0)
      return {};

   ObjectInfo retVal = { ObjectKind::TempLocalAddress };
   retVal.reference = allocateLocalAddress(scope, sizeInfo.size, false);
   retVal.extra = sizeInfo.size;

   scope.syncStack();

   return retVal;
}

ObjectInfo Compiler::Expression :: saveAddressToTemplocal(ObjectInfo object)
{
   SizeInfo sizeInfo = { scope.moduleScope->ptrSize };
   int tempLocal = allocateLocalAddress(scope, sizeInfo.size, false);

   writeObjectInfo(object);
   writer->appendNode(BuildKey::LoadAddressToIndex);
   if (sizeInfo.size == 8) {
      writer->appendNode(BuildKey::SavingLongIndex, tempLocal);
   }
   else writer->appendNode(BuildKey::SavingIndex, tempLocal);

   return { ObjectKind::TempLocalAddress, scope.moduleScope->ptrSize == 8 ? V_PTR64 : V_PTR32, (ref_t)tempLocal };
}

ObjectInfo Compiler::Expression :: saveToTempLocal(ObjectInfo object)
{
   if (object.kind == ObjectKind::Extern) {
      auto sizeInfo = compiler->_logic->defineStructSize(*scope.moduleScope, object.typeInfo.typeRef);
      int tempLocal = allocateLocalAddress(scope, sizeInfo.size, false);

      if (sizeInfo.size == 8) {
         writer->appendNode(BuildKey::SavingLongIndex, tempLocal);
      }
      else writer->appendNode(BuildKey::SavingIndex, tempLocal);

      return { ObjectKind::TempLocalAddress, object.typeInfo, (ref_t)tempLocal };
   }
   else if (object.kind == ObjectKind::FloatExtern) {
      auto sizeInfo = compiler->_logic->defineStructSize(*scope.moduleScope, object.typeInfo.typeRef);
      int tempLocal = allocateLocalAddress(scope, sizeInfo.size, false);

      writer->appendNode(BuildKey::SavingFloatIndex, tempLocal);

      return { ObjectKind::TempLocalAddress, object.typeInfo, (ref_t)tempLocal };
   }
   else {
      int tempLocal = scope.newTempLocal();
      writeObjectInfo(object);
      writer->appendNode(BuildKey::Assigning, tempLocal);

      return { ObjectKind::TempLocal, object.typeInfo, (ref_t)tempLocal };
   }
}

ref_t Compiler::Expression::mapNested(ExpressionAttribute mode)
{
   ref_t nestedRef = 0;
   if (EAttrs::testAndExclude(mode, EAttr::RootSymbol)) {
      SymbolScope* owner = Scope::getScope<SymbolScope>(scope, Scope::ScopeLevel::Symbol);
      if (owner)
         nestedRef = owner->reference;
   }
   else if (EAttrs::testAndExclude(mode, EAttr::Root) && EAttrs::test(mode, EAttr::RetValExpected)) {
      MethodScope* ownerMeth = Scope::getScope<MethodScope>(scope, Scope::ScopeLevel::Method);
      if (ownerMeth && ownerMeth->checkHint(MethodHint::Constant)) {
         ref_t dummyRef = 0;
         // HOTFIX : recognize property constant

         IdentifierString name(scope.module->resolveReference(scope.getClassRef()));
         if ((*name).endsWith(CLASSCLASS_POSTFIX))
            name.truncate(name.length() - getlength(CLASSCLASS_POSTFIX));

         name.append('#');
         name.append(scope.module->resolveAction(getAction(ownerMeth->message), dummyRef));

         nestedRef = ownerMeth->module->mapReference(*name);
      }
   }

   if (!nestedRef)
      nestedRef = scope.moduleScope->mapAnonymous();

   return nestedRef;
}

ObjectInfo Compiler::Expression :: compileNested(InlineClassScope& classScope, ExpressionAttribute mode)
{
   bool paramMode = EAttrs::test(mode, EAttr::Parameter);
   ref_t nestedRef = classScope.reference;
   if (test(classScope.info.header.flags, elVirtualVMT))
      nestedRef = classScope.info.header.parentRef;

   if (test(classScope.info.header.flags, elStateless)) {
      ObjectInfo retVal = { ObjectKind::Singleton, { nestedRef }, nestedRef };

      return retVal;
   }
   else {
      ObjectInfo retVal = { ObjectKind::Object, { nestedRef }, 0 };

      int preservedClosure = 0;
      compileNestedInitializing(classScope, nestedRef, preservedClosure);

      // call init handler if is available
      if (classScope.info.methods.exist(scope.moduleScope->buildins.init_message)) {
         compiler->compileInlineInitializing(*writer, classScope, {});
      }

      if (paramMode || preservedClosure) {
         retVal = saveToTempLocal(retVal);

         if (updatedOuterArgs && preservedClosure)
            (*updatedOuterArgs)[preservedClosure] = retVal;
      }

      return retVal;
   }
}

ObjectInfo Compiler::Expression :: compileOperation(SyntaxNode node, ArgumentsInfo& messageArguments,
   int operatorId, TypeInfo expectedType)
{
   if (messageArguments.count() > 1 && messageArguments[1].kind == ObjectKind::IntLiteral) {
      // try to typecast int literal if possible
      convertIntLiteralForOperation(node, operatorId, messageArguments);
   }

   ObjectInfo loperand = messageArguments[0];

   pos_t      argLen = 1;
   ref_t      arguments[3] = {};
   arguments[0] = loperand.typeInfo.typeRef;
   if (messageArguments.count() > 1) {
      arguments[argLen++] = compiler->retrieveType(scope, messageArguments[1]);
   }
   if (messageArguments.count() > 2) {
      arguments[argLen++] = compiler->retrieveType(scope, messageArguments[2]);
   }

   bool unwrapTarget = false;
   switch (operatorId) {
      case SET_INDEXER_OPERATOR_ID:
         if (CompilerLogic::isPrimitiveArrRef(arguments[0])
            && compiler->_logic->isCompatible(*scope.moduleScope, { arguments[1] }, { loperand.typeInfo.elementRef }, CompatibleMode::None))
         {
            // HOTFIX : for the generic binary array, recognize the element type
            arguments[1] = V_ELEMENT;
         }
         break;
      case LEN_OPERATOR_ID:
         if (!isPrimitiveRef(arguments[0]) && compiler->_logic->isDynamic(*scope.moduleScope, arguments[0]))
            unwrapTarget = true;
         break;
      case EQUAL_OPERATOR_ID:
      case NOTEQUAL_OPERATOR_ID:
         if (loperand.mode == TargetMode::ReferenceOp && messageArguments[1].mode == TargetMode::ReferenceOp) {
            // COMPILER MAGIC : treat the operands as references
            arguments[0] = arguments[1] = V_POINTER;
         }
         break;
      default:
         break;
   }

   ref_t outputRef = 0;
   bool  needToAlloc = false;
   BuildKey op = compiler->_logic->resolveOp(*scope.moduleScope, operatorId, unwrapTarget, arguments, argLen, outputRef);

   ObjectInfo retVal = {};
   if (op != BuildKey::None) {
      // HTOFIX : mutable operation is not allowed for read-only loperand
      if (isReadOnlyOperand(loperand.kind) && isLOperandMutable(operatorId))
         scope.raiseError(errAssigningRealOnly, node);

      ObjectInfo roperand = {};
      ObjectInfo ioperand = {};

      if (messageArguments.count() > 1)
         roperand = messageArguments[1];
      if (messageArguments.count() > 2)
         ioperand = messageArguments[2];

      if (outputRef == V_ELEMENT) {
         if (!loperand.typeInfo.isPrimitive() || !loperand.typeInfo.elementRef) {
            outputRef = compiler->_logic->retrieveElementRef(*scope.moduleScope, loperand.typeInfo.typeRef);
         }
         else outputRef = loperand.typeInfo.elementRef;
      }

      if (op == BuildKey::NilCondOp) {
         // NOTE : the nil operation need only one (not nil) operand
         if (loperand.typeInfo.typeRef == V_NIL) {
            loperand = roperand;
         }

         roperand = {};
      }
      else if (op != BuildKey::ObjArrayOp && outputRef && compiler->_logic->isEmbeddable(*scope.moduleScope, outputRef))
         needToAlloc = true;

      if (needToAlloc) {
         retVal = allocateResult(outputRef);
      }
      else retVal = { ObjectKind::Object, { outputRef }, 0 };

      // box argument locally if required
      loperand = boxArgumentLocally(loperand, true, false);
      roperand = boxArgumentLocally(roperand, true, false);

      writeObjectInfo(loperand);
      writer->appendNode(BuildKey::SavingInStack, 0);

      if (roperand.kind != ObjectKind::Unknown) {
         writeObjectInfo(roperand);
         writer->appendNode(BuildKey::SavingInStack, 1);
      }

      if (ioperand.kind != ObjectKind::Unknown)
         writeObjectInfo(ioperand);

      if (needToAlloc) {
         // NOTE : for allowing build tree tranformation, the target must be an operation argument
         writer->newNode(op, retVal.argument);
      }
      else writer->newNode(op, operatorId);

      writer->appendNode(BuildKey::OperatorId, operatorId); // HOTFIX : please provide the operator id for all operation, to make sure all operations can be correctly saved

      switch (op) {
         case BuildKey::BinaryArraySOp:
         case BuildKey::BinaryArrayOp:
            writer->appendNode(BuildKey::Size, compiler->_logic->defineStructSize(*scope.moduleScope, loperand.typeInfo.elementRef).size);
            break;
         case BuildKey::BoolSOp:
         case BuildKey::IntCondOp:
         case BuildKey::UIntCondOp:
         case BuildKey::ByteCondOp:
         case BuildKey::UByteCondOp:
         case BuildKey::ShortCondOp:
         case BuildKey::UShortCondOp:
         case BuildKey::LongCondOp:
         case BuildKey::LongIntCondOp:
         case BuildKey::RealCondOp:
         case BuildKey::FloatCondOp:
         case BuildKey::NilCondOp:
         case BuildKey::RefCondOp:
            writer->appendNode(BuildKey::TrueConst, scope.moduleScope->branchingInfo.trueRef);
            writer->appendNode(BuildKey::FalseConst, scope.moduleScope->branchingInfo.falseRef);
            break;
         default:
            break;
      }

      writer->closeNode();

      scope.reserveArgs(argLen);

      if (op == BuildKey::NilCondOp && branchVerification) {
         if (operatorId == EQUAL_OPERATOR_ID) {
            branchVerification->notTrueOnes.add(loperand);
         }
         else branchVerification->trueOnes.add(loperand);
      }
   }
   else {
      mssg_t message = resolveOperatorMessage(scope.moduleScope, operatorId);
      if (!message)
         scope.raiseError(errInvalidOperation, node);

      if (messageArguments.count() > 2) {
         overwriteArgCount(message, 3);

         // HOTFIX : index argument should be the second one
         ObjectInfo tmp = messageArguments[1];
         messageArguments[1] = messageArguments[2];
         messageArguments[2] = tmp;

         ref_t tmpRef = arguments[1];
         if (tmpRef == V_ELEMENT)
            tmpRef = loperand.typeInfo.elementRef;

         arguments[1] = arguments[2];
         arguments[2] = tmpRef;
      }

      retVal = compileWeakOperation(node, arguments, argLen, loperand,
         messageArguments, message, expectedType);
   }

   return retVal;
}

static inline void loadArguments(Compiler::InlineScope& scope, SyntaxNode node, ArgumentsInfo& arguments)
{
   int index = 0;
   SyntaxNode current = node.findChild(SyntaxKey::Parameter);
   while (current != SyntaxKey::None) {
      if (current == SyntaxKey::Parameter) {
         assert(index < arguments.count_int());

         scope.arguments.add(current.identifier(), arguments[index++]);
      }
      current = current.nextNode();
   }
}

ObjectInfo Compiler::Expression :: compileInlineOperation(ref_t inlineTreeRef, ArgumentsInfo& arguments, ref_t outputRef)
{
   auto inlineInfo = scope.moduleScope->getSection(scope.module->resolveReference(inlineTreeRef), mskInlineInfo, false);

   SyntaxTree inlineExpTree;
   inlineExpTree.load(inlineInfo.section);

   NamespaceScope* ns = Scope::getScope<NamespaceScope>(scope, Scope::ScopeLevel::Namespace);
   InlineScope inlineScope(scope.parent, ns);
   loadArguments(inlineScope, inlineExpTree.readRoot(), arguments);

   // inject inline scope
   scope.parent = &inlineScope;

   ObjectInfo retVal = compile(inlineExpTree.readRoot().findChild(SyntaxKey::Expression), outputRef, EAttr::None);

   // remove inline scope
   scope.parent = inlineScope.parent;

   return retVal;
}

ObjectInfo Compiler::Expression::compileNativeConversion(SyntaxNode node, ObjectInfo source, ref_t operationKey)
{
   ObjectInfo retVal = {};

   source = boxArgumentLocally(source, false, false);

   switch (operationKey) {
      case INT8_32_CONVERSION:
         retVal = allocateResult(compiler->resolvePrimitiveType(*scope.moduleScope, { V_INT32 }, false));

         writeObjectInfo(retVal);
         writer->appendNode(BuildKey::SavingInStack, 0);

         writeObjectInfo(source);

         writer->appendNode(BuildKey::ConversionOp, operationKey);
         break;
      case INT16_32_CONVERSION:
         retVal = allocateResult(compiler->resolvePrimitiveType(*scope.moduleScope, { V_INT32 }, false));

         writeObjectInfo(retVal);
         writer->appendNode(BuildKey::SavingInStack, 0);

         writeObjectInfo(source);

         writer->appendNode(BuildKey::ConversionOp, operationKey);
         break;
      case INT32_64_CONVERSION:
         retVal = allocateResult(compiler->resolvePrimitiveType(*scope.moduleScope, { V_INT64 }, false));

         writeObjectInfo(retVal);
         writer->appendNode(BuildKey::SavingInStack, 0);

         writeObjectInfo(source);

         writer->appendNode(BuildKey::ConversionOp, operationKey);
         break;
      case INT8_64_CONVERSION:
         retVal = allocateResult(compiler->resolvePrimitiveType(*scope.moduleScope, { V_INT64 }, false));

         writeObjectInfo(retVal);
         writer->appendNode(BuildKey::SavingInStack, 0);

         writeObjectInfo(source);

         writer->appendNode(BuildKey::ConversionOp, operationKey);
         break;
      case INT32_FLOAT64_CONVERSION:
      case INT32_FLOAT32_CONVERSION:
         retVal = allocateResult(compiler->resolvePrimitiveType(*scope.moduleScope, { operationKey == INT32_FLOAT32_CONVERSION ? V_FLOAT32 : V_FLOAT64 }, false));

         writeObjectInfo(retVal);
         writer->appendNode(BuildKey::SavingInStack, 0);

         writeObjectInfo(source);

         writer->appendNode(BuildKey::ConversionOp, operationKey);
         break;
      case INT16_64_CONVERSION:
         retVal = allocateResult(compiler->resolvePrimitiveType(*scope.moduleScope, { V_INT64 }, false));

         writeObjectInfo(retVal);
         writer->appendNode(BuildKey::SavingInStack, 0);

         writeObjectInfo(source);

         writer->appendNode(BuildKey::ConversionOp, operationKey);
         break;
      case INT16_FLOAT64_CONVERSION:
         retVal = allocateResult(compiler->resolvePrimitiveType(*scope.moduleScope, { V_FLOAT64 }, false));

         writeObjectInfo(retVal);
         writer->appendNode(BuildKey::SavingInStack, 0);

         writeObjectInfo(source);

         writer->appendNode(BuildKey::ConversionOp, operationKey);
         break;
      case UINT32_64_CONVERSION:
      case UINT16_64_CONVERSION:
         retVal = allocateResult(compiler->resolvePrimitiveType(*scope.moduleScope, { V_INT64 }, false));

         writeObjectInfo(retVal);
         writer->appendNode(BuildKey::SavingInStack, 0);

         writeObjectInfo(source);

         writer->appendNode(BuildKey::ConversionOp, operationKey);
         break;
      case UINT32_FLOAT64_CONVERSION:
      case UINT16_FLOAT64_CONVERSION:
         retVal = allocateResult(compiler->resolvePrimitiveType(*scope.moduleScope, { V_FLOAT64 }, false));

         writeObjectInfo(retVal);
         writer->appendNode(BuildKey::SavingInStack, 0);

         writeObjectInfo(source);

         writer->appendNode(BuildKey::ConversionOp, operationKey);
         break;
      default:
         scope.raiseError(errInvalidOperation, node);
         break;
   }

   return retVal;
}

ObjectInfo Compiler::Expression::allocateResult(ref_t resultRef)
{
   SizeInfo info = compiler->_logic->defineStructSize(*scope.moduleScope, resultRef);
   if (info.size > 0) {
      ObjectInfo retVal = declareTempStructure(info);
      retVal.typeInfo.typeRef = resultRef;

      return retVal;
   }
   else throw InternalError(errFatalError);
}

void Compiler::Expression :: resolvedExtensionTemplate(ObjectInfo target, MessageCallContext& messageContext)
{
   ref_t objectRef = compiler->resolveStrongType(scope, target.typeInfo);

   int resolvedStackSafeAttr = 0;
   ref_t resolvedMessage = messageContext.weakMessage;
   ref_t extensionRef = compiler->mapExtension(*writer, scope, messageContext,
      objectRef, resolvedMessage, resolvedStackSafeAttr, withDebugInfo, true);

   if (extensionRef) {
      scope.module->resolveAction(getAction(resolvedMessage), messageContext.implicitSignatureRef);
   }
}

bool Compiler::Expression::validateShortCircle(mssg_t message, ObjectInfo target)
{
   ref_t targetRef = 0;
   switch (target.kind) {
      case ObjectKind::Class:
         targetRef = target.reference;
         break;
      case ObjectKind::ConstructorSelf:
         targetRef = target.extra;
         break;
      default:
         targetRef = target.typeInfo.typeRef;
         break;
   }

   MethodScope* methodScope = Scope::getScope<MethodScope>(scope, Scope::ScopeLevel::Method);
   if (methodScope != nullptr) {
      return (methodScope->message == message && methodScope->getClassRef() == targetRef);
   }

   return false;
}

void Compiler::Expression::showContextInfo(mssg_t message, ref_t targetRef, int infoMessage)
{
   IdentifierString messageName;
   ByteCodeUtil::resolveMessageName(messageName, scope.module, message);

   compiler->_errorProcessor->info(infoMessage, *messageName);

   ustr_t name = scope.module->resolveReference(targetRef);
   if (!name.empty())
      compiler->_errorProcessor->info(infoTargetClass, name);

   MethodScope* methodScope = Scope::getScope<MethodScope>(scope, Scope::ScopeLevel::Method);
   if (methodScope != nullptr) {
      messageName.clear();
      ByteCodeUtil::resolveMessageName(messageName, scope.module, methodScope->message);

      name = scope.module->resolveReference(methodScope->getClassRef(false));
      if (!name.empty()) {
         messageName.insert(".", 0);
         messageName.insert(name, 0);
      }

      compiler->_errorProcessor->info(infoScopeMethod, *messageName);
   }
}

inline static bool isArgUnboxingRequired(ArgumentListType argType)
{
   return argType == ArgumentListType::VariadicArgListWithTypecasting 
      || argType == ArgumentListType::VariadicArgList
      || argType == ArgumentListType::SpreadingArgList;
}

inline static BuildKey defineLenOp(ArgumentListType argType)
{
   switch (argType) {
      case ArgumentListType::VariadicArgList:
      case ArgumentListType::VariadicArgListWithTypecasting:
         return BuildKey::VArgSOp;
      case ArgumentListType::SpreadingArgList:
         return BuildKey::ObjArraySOp;
      case ArgumentListType::Normal:
      default:
         return BuildKey::None;
   }
}

void Compiler::Expression :: writeMessageArguments(ObjectInfo& target,
   mssg_t message, ArgumentsInfo& arguments, ObjectInfo& lenLocal, int& stackSafeAttr,
   bool targetOverridden, bool found, ArgumentListType argType, bool stackSafe)
{
   if (targetOverridden) {
      target = boxArgument(target, stackSafe, false, false);
   }

   if (!found)
      stackSafeAttr = 0;

   pos_t counter = arguments.count_pos();
   if (isArgUnboxingRequired(argType)) {
      counter--;

      lenLocal = declareTempLocal(scope.moduleScope->buildins.intReference, false);

      // get length
      writeObjectInfo(arguments[counter]);
      writer->appendNode(BuildKey::SavingInStack);
      writer->newNode(defineLenOp(argType), lenLocal.argument);
      writer->appendNode(BuildKey::OperatorId, LEN_OPERATOR_ID);
      writer->closeNode();

      if (argType == ArgumentListType::SpreadingArgList) {
         writer->appendNode(BuildKey::LoadingIndex, lenLocal.argument);
         writer->newNode(BuildKey::SpreadArgument, arguments[counter].argument);
         writer->appendNode(BuildKey::Value, counter);
         writer->closeNode();
      }
      else if (argType == ArgumentListType::VariadicArgListWithTypecasting && arguments[counter].typeInfo.elementRef != scope.moduleScope->buildins.superReference) {
         // if we need to typecast the each item of the variadic argument list
         ObjectInfo tempLocal = declareTempLocal(scope.moduleScope->buildins.intReference, false);
         mssg_t typecastMssg = mapTypecasting(scope.module, arguments[counter].typeInfo.elementRef);

         writer->newNode(BuildKey::UnboxAndCallMessage, arguments[counter].argument);
         writer->appendNode(BuildKey::Value, counter);
         writer->appendNode(BuildKey::Length, lenLocal.reference);
         writer->appendNode(BuildKey::TempVar, tempLocal.reference);
         writer->appendNode(BuildKey::Message, typecastMssg);
         writer->closeNode();
      }
      else {
         writer->appendNode(BuildKey::LoadingIndex, lenLocal.argument);
         writer->newNode(BuildKey::UnboxMessage, arguments[counter].argument);
         writer->appendNode(BuildKey::Value, counter);
         writer->closeNode();
      }
   }

   // box the arguments if required
   int argMask = 1;
   for (unsigned int i = 0; i < counter; i++) {
      // NOTE : byref dynamic arg can be passed semi-directly (via temporal variable) if the method resolved directly
      ObjectInfo arg = boxArgument(arguments[i],
         test(stackSafeAttr, argMask), false, found);

      arguments[i] = arg;
      argMask <<= 1;
   }

   if (isOpenArg(message) && argType == ArgumentListType::Normal) {
      // NOTE : in case of unboxing variadic argument, the terminator is already copied
      arguments.add({ ObjectKind::Terminator });
      counter++;
   }

   for (unsigned int i = counter; i > 0; i--) {
      ObjectInfo arg = arguments[i - 1];

      writeObjectInfo(arg);
      writer->appendNode(BuildKey::SavingInStack, i - 1);
   }
}

bool Compiler::Expression::resolveAutoType(ObjectInfo source, ObjectInfo& target)
{
   TypeInfo sourceInfo = compiler->resolveStrongTypeInfo(scope, source.typeInfo);

   if (!compiler->_logic->validateAutoType(*scope.moduleScope, sourceInfo))
      return false;

   int size = 0;
   int extra = 0;
   if (compiler->_logic->isEmbeddableStruct(*scope.moduleScope, sourceInfo) && target.kind == ObjectKind::Local) {
      // Bad luck : it is a auto structure, we have to reallocate the variable
      size = align(compiler->_logic->defineStructSize(*scope.moduleScope, sourceInfo.typeRef).size,
         scope.moduleScope->rawStackAlignment);

      extra = allocateLocalAddress(scope, size, false);
   }

   return scope.resolveAutoType(target, sourceInfo, size, extra);
}

ObjectInfo Compiler::Expression::boxArgument(ObjectInfo info, bool stackSafe, bool boxInPlace, bool allowingRefArg, ref_t targetRef)
{
   ObjectInfo retVal = { ObjectKind::Unknown };

   info = boxArgumentLocally(info, stackSafe, false);

   if (info.kind == ObjectKind::DistributedTypeList || (!stackSafe && isBoxingRequired(info, allowingRefArg))) {
      ObjectKey key = { info.kind, info.reference };

      if (!boxInPlace)
         retVal = scope.tempLocals.get(key);

      if (retVal.kind == ObjectKind::Unknown) {
         retVal = boxArgumentInPlace(info, targetRef);

         if (!boxInPlace)
            scope.tempLocals.add(key, retVal);
      }
   }
   else if (info.kind == ObjectKind::RefLocal) {
      ObjectKey key = { info.kind, info.reference };

      if (!boxInPlace)
         retVal = scope.tempLocals.get(key);

      if (retVal.kind == ObjectKind::Unknown) {
         if (!allowingRefArg) {
            info.kind = ObjectKind::Local;

            retVal = boxArgumentInPlace(info, targetRef);
         }
         else retVal = boxRefArgumentLocallyInPlace(info, targetRef);

         if (!boxInPlace)
            scope.tempLocals.add(key, retVal);
      }
   }
   else if (info.kind == ObjectKind::VArgParam && !stackSafe) {
      retVal = boxVariadicArgument(info);
   }
   else retVal = info;

   return retVal;
}

ObjectInfo Compiler::Expression::boxLocally(ObjectInfo info, bool stackSafe, bool noLocalUnboxing)
{
   // allocating temporal variable
   ObjectInfo tempLocal = {};
   bool fixedArray = false;
   int fixedSize = 0;
   if ((info.typeInfo.isPrimitive() && compiler->_logic->isPrimitiveArrRef(info.typeInfo.typeRef))
      || compiler->_logic->isEmbeddableArray(*scope.moduleScope, info.typeInfo.typeRef))
   {
      fixedSize = defineFieldSize(scope, info);

      tempLocal = declareTempStructure({ fixedSize });
      tempLocal.typeInfo = info.typeInfo;

      fixedArray = true;
   }
   else tempLocal = declareTempLocal(info.typeInfo.typeRef, false);

   if (stackSafe && !noLocalUnboxing) {
      tempLocal.mode = TargetMode::LocalUnboxingRequired;

      scope.tempLocals.add({ info.kind, info.reference }, tempLocal);
   }

   writeObjectInfo(tempLocal);
   writer->appendNode(BuildKey::SavingInStack, 0);

   writeObjectInfo(scope.mapSelf());

   switch (info.kind) {
      case ObjectKind::FieldAddress:
      case ObjectKind::ReadOnlyFieldAddress:
         writer->newNode(BuildKey::CopyingAccField, info.reference);
         break;
      case ObjectKind::StaticConstField:
         writer->appendNode(BuildKey::ClassOp, CLASS_OPERATOR_ID);
         writer->appendNode(BuildKey::Field, info.reference);
         writer->newNode(BuildKey::CopyingAccField, 0);
         break;
      case ObjectKind::ClassStaticConstField:
         writer->appendNode(BuildKey::Field, info.reference);
         writer->newNode(BuildKey::CopyingAccField, 0);
         break;
      case ObjectKind::StaticField:
         writer->appendNode(BuildKey::StaticVar, info.reference);
         writer->newNode(BuildKey::CopyingAccField, 0);
         break;
      case ObjectKind::StaticThreadField:
         writer->appendNode(BuildKey::ThreadVar, info.reference);
         writer->newNode(BuildKey::CopyingAccField, 0);
         break;
      default:
         writer->appendNode(BuildKey::Field, info.reference);
         writer->newNode(BuildKey::CopyingAccField, 0);
         break;
   }

   writer->appendNode(BuildKey::Size, tempLocal.extra);
   writer->closeNode();

   if (!stackSafe) {
      ObjectInfo dynamicTempLocal = {};
      if (fixedArray) {
         ref_t typeRef = info.typeInfo.isPrimitive()
            ? compiler->resolvePrimitiveType(*scope.moduleScope, info.typeInfo, false) : info.typeInfo.typeRef;

         dynamicTempLocal = declareTempLocal(typeRef, true);

         writer->newNode(BuildKey::CreatingStruct, fixedSize);
         writer->appendNode(BuildKey::Type, typeRef);
         writer->closeNode();

         writer->appendNode(BuildKey::Assigning, dynamicTempLocal.argument);

         writeObjectInfo(tempLocal);
         writer->appendNode(BuildKey::SavingInStack, 0);
         writeObjectInfo(dynamicTempLocal);

         writer->newNode(BuildKey::CopyingToAcc, tempLocal.reference);
         writer->appendNode(BuildKey::Size, fixedSize);
         writer->closeNode();

         dynamicTempLocal.mode = TargetMode::UnboxingRequired;
      }
      else dynamicTempLocal = boxArgument(tempLocal, false, true, false);

      scope.tempLocals.add({ info.kind, info.reference }, dynamicTempLocal);

      return dynamicTempLocal;
   }
   else return tempLocal;
}

ObjectInfo Compiler::Expression::boxPtrLocally(ObjectInfo info)
{
   ObjectInfo tempLocal = declareTempLocal(info.typeInfo.typeRef, false);

   writeObjectInfo(info);
   writer->appendNode(BuildKey::SavingInStack, 0);

   writeObjectInfo(tempLocal);

   writer->appendNode(BuildKey::SetImmediateField);

   return tempLocal;
}

ObjectInfo Compiler::Expression :: boxEncapseField(ObjectInfo info, bool stackSafe)
{
   ObjectInfo tempLocal = declareTempLocal(info.typeInfo.typeRef, false);

   bool dummy = false;
   compileAssigningOp(tempLocal, info, dummy);

   return boxArgumentLocally(tempLocal, stackSafe, false);
}

void Compiler::Expression::unboxArgumentLocaly(ObjectInfo temp, ObjectKey key)
{
   bool dummy = false;
   if ((temp.typeInfo.isPrimitive() && compiler->_logic->isPrimitiveArrRef(temp.typeInfo.typeRef))
      || compiler->_logic->isEmbeddableArray(*scope.moduleScope, temp.typeInfo.typeRef))
   {
      int size = defineFieldSize(scope, { key.value1, temp.typeInfo, key.value2 });

      compileAssigningOp({ key.value1, temp.typeInfo, key.value2, size }, temp, dummy);
   }
   else compileAssigningOp({ key.value1, temp.typeInfo, key.value2 }, temp, dummy);
}

ref_t Compiler::Expression :: mapExtension(ref_t targetRef, MessageCallContext& messageContext, 
   mssg_t& message, int& resolvedStackSafeAttr)
{
   return compiler->mapExtension(*writer, scope, messageContext,
      targetRef, message, resolvedStackSafeAttr, withDebugInfo);
}

void Compiler::Expression::unboxOuterArgs()
{
   // first argument is a closure
   ObjectInfo closure;

   for (pos_t i = 0; i != updatedOuterArgs->count_pos(); i++) {
      bool dummy = false;

      ObjectInfo info = (*updatedOuterArgs)[i];
      if (info.kind == ObjectKind::ContextInfo) {
         closure = (*updatedOuterArgs)[++i];
         closure.kind = ObjectKind::LocalField;
      }
      else if (info.kind == ObjectKind::MemberInfo) {
         ObjectInfo source = (*updatedOuterArgs)[++i];

         if (source.kind == ObjectKind::Local) {
            closure.extra = info.reference;
            compileAssigningOp(source, closure, dummy);
         }
         else if (source.kind == ObjectKind::LocalAddress) {
            closure.extra = info.reference;
            compileAssigningOp(source, closure, dummy);
         }
         else if (source.kind == ObjectKind::Outer || (source.kind == ObjectKind::TempLocal && (source.mode == TargetMode::RefUnboxingRequired || source.mode == TargetMode::LocalAddressUnboxingRequired))) {
            // ignore outer fields
         }
         else assert(false);
      }
      else assert(false);
   }
}

bool Compiler::Expression :: isUnboxingRequiredForTempLocal(ObjectInfo tempLocal)
{
   ObjectKey key = { ObjectKind::RefLocal, tempLocal.reference };
   ObjectInfo temp = scope.tempLocals.get(key);

   return (temp.kind != ObjectKind::Unknown && isUnboxingRequired(temp.mode));
}

void Compiler::Expression::convertIntLiteralForOperation(SyntaxNode node, int operatorId, ArgumentsInfo& messageArguments)
{
   if (!DoesOperationSupportConvertableIntLiteral(operatorId))
      return;

   ObjectInfo literal = {};
   ref_t loperandRef = messageArguments[0].typeInfo.typeRef;
   switch (loperandRef) {
      case V_INT16ARRAY:
         literal = convertIntLiteral(scope, node, messageArguments[1], V_INT16, true);
         break;
      case V_INT8ARRAY:
         literal = convertIntLiteral(scope, node, messageArguments[1], V_INT8, true);
         break;
      case V_UINT8ARRAY:
         literal = convertIntLiteral(scope, node, messageArguments[1], V_UINT8, true);
         break;
      case V_BINARYARRAY:
         literal = convertIntLiteral(scope, node, messageArguments[1],
            compiler->_logic->retrievePrimitiveType(*scope.moduleScope, messageArguments[0].typeInfo.elementRef), true);
         break;
      default:
      {
         literal = convertIntLiteral(scope, node, messageArguments[1],
            compiler->_logic->retrievePrimitiveType(*scope.moduleScope, loperandRef), true);

         break;
      }
   }

   if (literal.kind != ObjectKind::Unknown)
      messageArguments[1] = literal;
}

ObjectInfo Compiler::Expression::boxArgumentInPlace(ObjectInfo info, ref_t targetRef)
{
   bool condBoxing = info.mode == TargetMode::Conditional && compiler->_withConditionalBoxing;
   ref_t typeRef = targetRef;
   if (!typeRef)
      typeRef = compiler->resolveStrongType(scope, info.typeInfo);

   ObjectInfo tempLocal = {};
   if (hasToBePresaved(info)) {
      info = saveToTempLocal(info);
   }
   tempLocal = declareTempLocal(typeRef);

   ClassInfo argInfo;
   compiler->_logic->defineClassInfo(*scope.moduleScope, argInfo, typeRef, false, true);

   ObjectInfo lenLocal = {};
   bool isBinaryArray = compiler->_logic->isEmbeddableArray(argInfo.header.flags);
   if (isBinaryArray) {
      int elementSize = -(int)argInfo.size;

      // get the length
      lenLocal = declareTempLocal(V_INT32, false);

      writeObjectInfo(info);
      writer->appendNode(BuildKey::SavingInStack, 0);
      writer->newNode(BuildKey::BinaryArraySOp, lenLocal.argument);
      writer->appendNode(BuildKey::OperatorId, LEN_OPERATOR_ID);
      writer->appendNode(BuildKey::Size, elementSize);
      writer->closeNode();

      // allocate the object
      writeObjectInfo(lenLocal);
      writer->appendNode(BuildKey::SavingInStack, 0);

      writer->newNode(BuildKey::NewArrayOp, typeRef);
      writer->appendNode(BuildKey::Size, argInfo.size);
      writer->closeNode();

      writer->appendNode(BuildKey::Assigning, tempLocal.argument);

      writeObjectInfo(info);
      writer->appendNode(BuildKey::SavingInStack, 0);

      writer->appendNode(BuildKey::LoadingIndex, lenLocal.reference);

      writeObjectInfo(tempLocal);

      copyArray(*writer, elementSize);
   }
   else if (compiler->_logic->isDynamic(argInfo.header.flags)) {
      // get the length
      lenLocal = declareTempLocal(V_INT32, false);

      writeObjectInfo(info, info.kind == ObjectKind::DistributedTypeList);
      writer->appendNode(BuildKey::SavingInStack, 0);
      writer->newNode(BuildKey::ObjArraySOp, lenLocal.argument);
      writer->appendNode(BuildKey::OperatorId, LEN_OPERATOR_ID);
      writer->closeNode();

      // allocate the object
      writeObjectInfo(lenLocal);
      writer->appendNode(BuildKey::SavingInStack, 0);

      writer->newNode(BuildKey::NewArrayOp, typeRef);
      writer->closeNode();

      writer->appendNode(BuildKey::Assigning, tempLocal.argument);

      writeObjectInfo(info, info.kind == ObjectKind::DistributedTypeList);
      writer->appendNode(BuildKey::SavingInStack, 0);

      writer->appendNode(BuildKey::LoadingIndex, lenLocal.reference);

      writeObjectInfo(tempLocal);

      copyArray(*writer, 0);
   }
   else {
      writeObjectInfo(info);

      if (condBoxing)
         writer->newNode(BuildKey::StackCondOp, IF_OPERATOR_ID);

      writer->appendNode(BuildKey::SavingInStack, 0);

      createObject(*writer, argInfo, typeRef);

      copyObjectToAcc(*writer, argInfo, tempLocal.reference);

      if (condBoxing)
         writer->closeNode();

      writer->appendNode(BuildKey::Assigning, tempLocal.argument);
   }

   if (!compiler->_logic->isReadOnly(argInfo.header.flags))
      tempLocal.mode = condBoxing ? TargetMode::ConditionalUnboxingRequired : TargetMode::UnboxingRequired;

   return tempLocal;
}

ObjectInfo Compiler::Expression :: boxRefArgumentLocallyInPlace(ObjectInfo info, ref_t targetRef)
{
   bool dummy = false;
   ref_t typeRef = targetRef;
   if (!typeRef)
      typeRef = compiler->resolveStrongType(scope, info.typeInfo);

   ObjectInfo tempLocal = declareTempLocal(typeRef);
   tempLocal.mode = TargetMode::RefUnboxingRequired;

   info.kind = ObjectKind::Local;
   compileAssigningOp(tempLocal, info, dummy);

   tempLocal.kind = ObjectKind::LocalReference;

   return tempLocal;
}

ObjectInfo Compiler::Expression :: boxRefArgumentInPlace(ObjectInfo info, ref_t targetRef)
{
   bool dummy = false;
   ref_t typeRef = targetRef;
   if (!typeRef)
      typeRef = compiler->resolveStrongType(scope, info.typeInfo);

   ObjectInfo tempLocal = declareTempLocal(typeRef);
   tempLocal.mode = TargetMode::RefUnboxingRequired;

   info.kind = ObjectKind::TempLocal;

   writeObjectInfo(info);
   writer->appendNode(BuildKey::SavingInStack, 0);

   // create a wrapper
   writer->newNode(BuildKey::CreatingClass, 1);
   writer->appendNode(BuildKey::Type, scope.moduleScope->buildins.superReference);
   writer->closeNode();
   writer->appendNode(BuildKey::FieldAssigning, 0);

   compileAssigningOp(tempLocal, { ObjectKind::Object }, dummy);

   return tempLocal;
}

ObjectInfo Compiler::Expression :: boxVariadicArgument(ObjectInfo info)
{
   bool dummy = false;
   ref_t elementRef = info.typeInfo.elementRef;
   if (!elementRef)
      elementRef = scope.moduleScope->buildins.superReference;

   ref_t typeRef = compiler->resolveArgArrayTemplate(*scope.moduleScope, elementRef, false);

   ObjectInfo destLocal = declareTempLocal(typeRef);
   ObjectInfo lenLocal = declareTempLocal(scope.moduleScope->buildins.intReference, false);

   // get length
   writeObjectInfo(info);
   writer->appendNode(BuildKey::SavingInStack);
   writer->newNode(BuildKey::VArgSOp, lenLocal.argument);
   writer->appendNode(BuildKey::OperatorId, LEN_OPERATOR_ID);
   writer->closeNode();

   // create  a dynamic array
   writeObjectInfo(lenLocal);
   writer->appendNode(BuildKey::SavingInStack);
   writer->appendNode(BuildKey::NewArrayOp, typeRef);
   compileAssigningOp(destLocal, { ObjectKind::Object, { typeRef }, 0 }, dummy);

   // copy the content
   // index len
   // src:sp[0]
   // dst:acc
   writer->appendNode(BuildKey::LoadingIndex, lenLocal.argument);
   writeObjectInfo(info);
   writer->appendNode(BuildKey::SavingInStack);
   writeObjectInfo(destLocal);
   writer->appendNode(BuildKey::CopyingArr);

   if (isPrimitiveRef(info.typeInfo.typeRef))
      info.typeInfo = compiler->resolveStrongTypeInfo(scope, info.typeInfo, false);

   if (info.typeInfo.typeRef && info.typeInfo.typeRef != typeRef) {
      // if the conversion is required
      ObjectInfo convInfo = convertObject({}, destLocal,
         info.typeInfo.typeRef, false, false, false, false);

      compileAssigningOp(destLocal, convInfo, dummy);

      destLocal.typeInfo = convInfo.typeInfo;
   }
   return destLocal;
}

void Compiler::Expression::compileAssigning(SyntaxNode node, ObjectInfo target, ObjectInfo source, bool noConversion)
{
   if (!noConversion) {
      source = convertObject(node, source,
         compiler->resolveStrongType(scope, target.typeInfo), false, false, false, false);
   }

   bool nillableOp = false;
   if (!compileAssigningOp(target, source, nillableOp))
      scope.raiseError(errInvalidOperation, node);

   if (nillableOp)
      handleNillableAssign(node, source);
}

void Compiler::Expression::compileConverting(SyntaxNode node, ObjectInfo source, ref_t targetRef, bool stackSafe)
{
   if (targetRef && targetRef != V_AUTO) {
      source = convertObject(node, source, targetRef, false, false, false, false);

      scope.syncStack();
   }

   writeObjectInfo(boxArgument(source, stackSafe, true, false));
}

// --- Compiler::MetaExpression ---

Compiler::MetaExpression::MetaExpression(Compiler* compiler, Scope* scope, Interpreter* interpreter)
   : CommonHelper(compiler), interpreter(interpreter), scope(scope)
{
}

void Compiler::MetaExpression::generateObject(SyntaxTreeWriter& writer, SyntaxNode node, bool& failed)
{
   ObjectInfo info = compiler->evalObject(/**interpreter, */*scope, node);
   if (info.kind == ObjectKind::Class) {
      writer.newNode(node.key);

      ustr_t refName = scope->module->resolveReference(info.reference);
      if (isWeakReference(refName)) {
         IdentifierString fullName(scope->module->name(), refName);

         writer.appendNode(SyntaxKey::globalreference, *fullName);
      }
      else writer.appendNode(SyntaxKey::globalreference, refName);

      writer.closeNode();
   }
   else {
      failed = true;
      SyntaxTree::copyNode(writer, node, true);
   }
}

void Compiler::MetaExpression::generateNameOperation(SyntaxTreeWriter& writer, SyntaxNode node, bool& failed)
{
   ObjectInfo info = compiler->evalExpression(*interpreter, *scope, node, {}, true, true);
   if (info.kind == ObjectKind::StringLiteral) {
      writer.newNode(SyntaxKey::Object);

      ustr_t s = scope->module->resolveConstant(info.reference);

      writer.appendNode(SyntaxKey::string, s);

      writer.closeNode();
   }
   else {
      SyntaxTree::copyNode(writer, node, true);
      failed = true;
   }
}

void Compiler::MetaExpression::generateExpression(SyntaxTreeWriter& writer, SyntaxNode node, bool& failed)
{
   writer.newNode(node.key);

   SyntaxNode current = node.firstChild();
   while (current != SyntaxKey::None) {
      switch (current.key) {
         case SyntaxKey::Object:
            generateObject(writer, current, failed);
            break;
         case SyntaxKey::NameOperation:
            generateNameOperation(writer, current, failed);
            break;
         case SyntaxKey::Message:
         case SyntaxKey::EOP:
            SyntaxTree::copyNode(writer, current, true);
            break;
         default:
            generateExpression(writer, current, failed);
            break;
      }

      current = current.nextNode();
   }

   writer.closeNode();
}

void Compiler::MetaExpression::generateMethod(SyntaxTreeWriter& writer, SyntaxNode node, bool& failed)
{
   writer.newNode(node.key);

   SyntaxNode current = node.firstChild();
   while (current != SyntaxKey::None) {
      switch (current.key) {
         case SyntaxKey::CodeBlock:
         case SyntaxKey::ReturnExpression:
         case SyntaxKey::Redirect:
            generateExpression(writer, current, failed);
            break;
         default:
            SyntaxTree::copyNode(writer, current, true);
            break;
      }

      current = current.nextNode();
   }

   writer.closeNode();
}

ObjectInfo Compiler::MetaExpression :: generateNestedConstant(SyntaxNode node, bool stopOnError, ref_t reference)
{
   MetaScope* metaScope = Scope::getScope<MetaScope>(*scope, Scope::ScopeLevel::Meta);
   if (metaScope) {
      SyntaxTree dummyTree;
      SyntaxTreeWriter writer(dummyTree);

      writer.newNode(SyntaxKey::Class, reference);
      writer.appendNode(SyntaxKey::Attribute, V_SINGLETON);

      bool failed = false;
      SyntaxNode current = node.firstChild();
      while (current != SyntaxKey::None) {
         switch (current.key) {
            case SyntaxKey::Method:
               generateMethod(writer, current, failed);
               break;
            default:
               return {};
         }

         current = current.nextNode();
      }

      writer.closeNode();

      if (failed && stopOnError)
         return {};

      SyntaxNode nsNode = node.parentNode();
      while (nsNode != SyntaxKey::Namespace)
         nsNode = nsNode.parentNode();

      SyntaxTreeWriter nsWriter(nsNode);
      SyntaxTree::copyNode(nsWriter, dummyTree.readRoot(), true);

      return { ObjectKind::Singleton, { reference }, reference };
   }
   else {
      TypeInfo parentInfo = { scope->moduleScope->buildins.superReference };
      EAttrs nestedMode = { EAttr::NestedDecl };
      compiler->declareExpressionAttributes(*scope, node, parentInfo, nestedMode);
      if (nestedMode.test(EAttr::RetrievingType)) {
         ClassScope* ownerScope = Scope::getScope<ClassScope>(*scope, Scope::ScopeLevel::Class);
         if (ownerScope) 
            parentInfo = { ownerScope->isClassClass() ? static_cast<ClassClassScope*>(ownerScope)->getProperClassRef() : ownerScope->reference};
      }

      ClassScope nestedScope(scope, parentInfo.typeRef, Visibility::Public, true);
      if (!compiler->_logic->defineClassInfo(*scope->moduleScope, nestedScope.info, parentInfo.typeRef, false, true) ||
         !test(nestedScope.info.header.flags, elStructureRole | elReadOnlyRole))
      {
         return {};
      }

      ArgumentsInfo args;
      SyntaxNode current = node.firstChild();
      bool invalid = false;
      auto field_it = nestedScope.info.fields.start();
      while (!invalid && current != SyntaxKey::None) {
         switch (current.key) {
            case SyntaxKey::Method:
            case SyntaxKey::Field:
               invalid = true;
               break;
            case SyntaxKey::AssignOperation:
            {
               if (field_it.eof())
                  invalid = true;

               MetaScope assigneeScope(&nestedScope, Scope::ScopeLevel::Class);

               ObjectInfo field = compiler->evalObject(assigneeScope, current.firstChild());
               ObjectInfo value = compiler->evalExpression(assigneeScope, current.findChild(SyntaxKey::Expression));
               if (field.kind == ObjectKind::FieldAddress && field.argument == (*field_it).offset && isConstant(value.kind)) {
                  invalid |= !compiler->_logic->isCompatible(*scope->moduleScope, value.typeInfo, field.typeInfo, CompatibleMode::IgnoreNils);

                  // HOTFIX : typecast int constant
                  if (!invalid && value.kind == ObjectKind::IntLiteral)
                     value.typeInfo = field.typeInfo;

                  args.add(value);
               }
               else scope->raiseError(errInvalidOperation, current); 

               ++field_it;
               break;
            }       
            case SyntaxKey::Idle:
            case SyntaxKey::Type:
            case SyntaxKey::Attribute:
               break;
            default:
               return {};
         }

         current = current.nextNode();
      }

      invalid |= !field_it.eof();

      return invalid ? ObjectInfo{} : interpreter->createConstCollection(reference, parentInfo.typeRef, args, true);
   }
}

// --- Compiler::MessageCallOp ---

Compiler::MessageCallOp :: MessageCallOp(Expression* expr, SyntaxNode node, ObjectInfo target, bool ignoreVariadics, bool asyncOp)
   : expr(expr), target(target), callScope({}), asyncOp(asyncOp), moduleScope(expr->scope.moduleScope), node(node)
{
   callScope.targetRef = expr->compiler->resolveStrongType(expr->scope, target.typeInfo);
   callScope.weakOp = target.mode == TargetMode::Weak;
   callScope.isSelfCall = isSelfCall(target);
   callScope.isSuperCall = target.kind == ObjectKind::SuperLocal;
   callScope.isClassClassOperation = isClassClassOperation(expr->scope, target);
   callScope.ignoreVariadics = ignoreVariadics;
   callScope.context.templateArgs;
}

bool Compiler::MessageCallOp :: isFunctionCall(pos_t argCount)
{
   if (!isFunctionMessage())
      return false;

   ref_t actionRef = moduleScope->module->mapAction(INVOKE_MESSAGE, 0, false);
   mssg_t expected = encodeMessage(actionRef, argCount, FUNCTION_MESSAGE);

   return callScope.context.weakMessage == expected;
}

void Compiler::MessageCallOp :: initOp(mssg_t message, EAttr attrs)
{
   callScope.ignoreExtensions = EAttrs::test(attrs, EAttr::NoExtension);
   callScope.context.weakMessage = message;
}

void Compiler::MessageCallOp :: initOp(mssg_t message, EAttr attrs, ref_t implicitSignatureRef)
{
   callScope.ignoreExtensions = EAttrs::test(attrs, EAttr::NoExtension);
   callScope.context.weakMessage = message;
   callScope.context.implicitSignatureRef = implicitSignatureRef;
}

void Compiler::MessageCallOp :: overrideOp(mssg_t message, ObjectInfo newTarget)
{
   callScope.context.weakMessage = message;
   overrideTarget(newTarget);
}

void Compiler::MessageCallOp :: overrideOp(mssg_t message)
{
   callScope.context.weakMessage = message;
}

void Compiler::MessageCallOp :: overrideTarget(ObjectInfo newTarget)
{
   target = newTarget;
   callScope.targetRef = expr->compiler->resolveStrongType(expr->scope, target.typeInfo);
}

void Compiler::MessageCallOp :: initTemplateArgs(SyntaxNode& argNode)
{
   callScope.context.templateArgCount = 0;
   while (argNode == SyntaxKey::TemplateArg) {
      templateArgs[callScope.context.templateArgCount++] = expr->compiler->resolveStrongTypeAttribute(expr->scope, argNode, TAttr::None).typeRef;

      argNode = argNode.nextNode();
   }

   callScope.context.templateArgs = templateArgs;
}

mssg_t Compiler::MessageCallOp :: resolveMessageAtCompileTime(ref_t& expectedSignRef, int& resolvedNillableArgs, EAttr& paramMode)
{
   if (callScope.weakOp)
      return 0;

   if (callScope.context.templateArgCount > 0) {
      // try to resolve the extension expected signature
      expr->resolvedExtensionTemplate(target, callScope.context);
      if (callScope.context.implicitSignatureRef)
         expectedSignRef = getArgumentSignature(moduleScope->module, callScope.context.implicitSignatureRef);
   }

   mssg_t resolvedMessage = expr->compiler->_logic->resolveSingleDispatch(*moduleScope,
      callScope.targetRef, callScope.context.weakMessage, callScope.isSelfCall, resolvedNillableArgs);

   if (isFunctionMessage() && asyncOp && resolvedMessage) {
      // check if the async function exists
      mssg_t asyncMessage = expr->compiler->overwriteAsAsyncFunction(expr->scope, resolvedMessage);

      CheckMethodResult dummy = {};
      if (MessagingLogic::checkMethod(*moduleScope, callScope.targetRef, asyncMessage, dummy)) {
         callScope.context.weakMessage = asyncMessage;
         resolvedMessage = asyncMessage;
      }
   }

   if (!resolvedMessage && !callScope.ignoreVariadics) {
      ref_t variadicMssg = MessagingLogic::resolveVariadicMessage(*moduleScope, callScope.context.weakMessage);

      resolvedMessage = expr->compiler->_logic->resolveSingleDispatch(*moduleScope,
         callScope.targetRef, variadicMssg, callScope.isSelfCall, resolvedNillableArgs);
      if (resolvedMessage) {
         callScope.context.weakMessage = variadicMssg;
         paramMode = paramMode | EAttr::WithVariadicArg;
      }
   }
   else paramMode = paramMode | EAttr::AllowGenericSignature;

   if (resolvedMessage)
      moduleScope->module->resolveAction(getAction(resolvedMessage), expectedSignRef);

   return resolvedMessage;
}

MessageResolution Compiler::MessageCallOp :: resolveByRefHandler(TypeInfo expectedType)
{
   return MessagingLogic::resolveByRefHandler(*expr, *moduleScope, callScope, expectedType);
}

ObjectInfo Compiler::MessageCallOp :: compile(MessageResolution resolution, ArgumentsInfo& arguments, ExpressionAttributes mode)
{
   bool checkShortCircle = EAttrs::testAndExclude(mode.attrs, EAttr::CheckShortCircle);
   bool allowPrivateCall = EAttrs::testAndExclude(mode.attrs, EAttr::AllowPrivateCall);
   bool indexedCallMode = false;

   ObjectInfo retVal(ObjectKind::Object);

   if (!resolution.resolved) {
      resolution = MessagingLogic::resolveMessageAtCompileTime(*expr, *moduleScope, callScope, false);
   }
   if (resolution.extensionRef) {
      // if extension was found - make it a operation target
      overrideTarget({ ObjectKind::ConstantRole, { resolution.extensionRef }, resolution.extensionRef });
   }
   bool functionMode = test(resolution.message, FUNCTION_MESSAGE);
   if (functionMode) {
      resolution.stackSafeAttr >>= 1;
   }
   else resolution.stackSafeAttr &= 0xFFFFFFFE; // exclude the stack safe target attribute, it should be set by compileMessage

   CheckMethodResult result = {};
   bool found = expr->resolveAndValidate(target, callScope.targetRef, resolution.message, result,
      target.mode == TargetMode::Weak, allowPrivateCall);
   if (found) {
      resolution.message = result.message;
   }
   else if (target.kind == ObjectKind::SelfLocal && target.mode == TargetMode::None) {
      MethodScope* methodScope = Scope::getScope<MethodScope>(expr->scope, Scope::ScopeLevel::Method);
      if (methodScope && methodScope->message == resolution.message) {
         // HOTFIX : if the target is selflocal -> mark as a weak operation
         target.mode = TargetMode::Weak;
         callScope.weakOp = true;
      }
   }

   if (callScope.targetRef == moduleScope->buildins.superReference || result.withCustomDispatcher)
      callScope.weakOp = true;

   BuildKey operation = BuildKey::CallOp;
   if (found) {
      if (result.throwOp)
         retVal.mode = TargetMode::ThrowOp;

      retVal.typeInfo = result.outputInfo;

      operation = defineCallOperation(result, retVal,
         arguments[0].kind == ObjectKind::VArgParam, checkShortCircle, indexedCallMode);

      if (operation != BuildKey::CallOp) {
         // if the method directly resolved and the target is not required to be dynamic, mark it as stacksafe
         if (result.stackSafe && !functionMode)
            resolution.stackSafeAttr |= 1;
      }

      if (EAttrs::testAndExclude(mode.attrs, EAttr::StackUnsafe))
         resolution.stackSafeAttr = 0;

      if (result.checkNillableArgs)
         expr->handleNillableArguments(node, arguments, result.nillableArgs);
   }
   else if (callScope.targetRef) {
      expr->handleUnsupportedMessageCall(node, resolution.message, callScope.targetRef,
         callScope.weakOp, EAttrs::test(mode.attrs, EAttr::StrongResolved));

      // treat it as a weak reference
      callScope.targetRef = 0;
      callScope.weakOp = true;
   }

   if (target.typeInfo.nillable) {
      // warn if the target is nullable
      expr->handleNillableMessageCall(node, resolution.message, target);
   }

   if (target.kind == ObjectKind::SuperLocal) {
      if (found) {
         // parent methods are always sealed
         operation = BuildKey::DirectCallOp;
      }
      else expr->scope.raiseError(errInvalidOperation, node);
   }
   if (operation != BuildKey::None) {
      bool targetOverridden = (target != arguments[0]);
      // COMPILER MAGIC : if inline operation is available and can be applied
      if (result.inlineExprRef && operation == BuildKey::DirectCallOp && expr->compiler->_optMode) {
         return expr->compileInlineOperation(result.inlineExprRef, arguments, result.outputInfo.typeRef);
      }

      compileCall(found, operation, resolution, result.stackSafe, arguments,
         indexedCallMode, targetOverridden, mode);
   }

   expr->scope.reserveArgs(arguments.count_pos());

   return retVal;
}

BuildKey Compiler::MessageCallOp :: defineCallOperation(CheckMethodResult& result, ObjectInfo& retVal,
   bool withVArgParam, bool checkShortCircle, bool& indexedCallMode)
{
   BuildKey operation = BuildKey::CallOp;

   switch ((MethodHint)result.kind) {
      case MethodHint::Sealed:
         if (result.constRef && expr->compiler->_optMode) {
            NamespaceScope* nsScope = Scope::getScope<NamespaceScope>(expr->scope, Scope::ScopeLevel::Namespace);

            retVal = nsScope->defineObjectInfo(result.constRef, EAttr::None, true);

            operation = BuildKey::None;
         }
         else operation = BuildKey::DirectCallOp;
         // HOTFIX : do not box the variadic argument target for the direct operation
         if (withVArgParam)
            result.stackSafe = true;

         if (checkShortCircle && expr->validateShortCircle(result.message, target)) {
            bool functionMode = test(result.message, FUNCTION_MESSAGE);
            if (expr->compiler->_verbose) {
               expr->showContextInfo(result.message, callScope.targetRef, infoMessageInfo);
            }

            if (target.kind == ObjectKind::ConstructorSelf) {
               expr->scope.raiseError(errRedirectToItself, node);
            }
            else expr->scope.raiseWarning(WARNING_LEVEL_1, wrnCallingItself, functionMode ? findFunctionNode(node) : findMessageNode(node));
         }

         break;
      case MethodHint::Fixed:
         operation = BuildKey::SemiDirectCallOp;
         break;
      case MethodHint::ByIndex:
         if (expr->compiler->_logic->isSealedClass(*moduleScope, callScope.targetRef)) {
            operation = BuildKey::DirectCallOp;
            // HOTFIX : resolve the origin of the static method
            if (test(result.message, STATIC_MESSAGE)) {
               callScope.targetRef = expr->compiler->_logic->resolveStaticMethodOrigin(*moduleScope, callScope.targetRef, result.message);

               assert(callScope.targetRef != 0);
            }
         }
         else operation = BuildKey::SemiDirectCallOp;

         indexedCallMode = true;
         break;
      default:
         break;
   }

   return operation;
}

inline static ArgumentListType defineArgListType(ExpressionAttributes& mode)
{
   if (EAttrs::testAndExclude(mode.attrs, EAttr::WithSpreadArg))
      return ArgumentListType::SpreadingArgList;

   bool vargCastingRequired = EAttrs::testAndExclude(mode.attrs, EAttr::WithVariadicArgCast);
   bool argUnboxingRequired = vargCastingRequired || EAttrs::testAndExclude(mode.attrs, EAttr::WithVariadicArg);

   return vargCastingRequired ?
      ArgumentListType::VariadicArgListWithTypecasting
      : (argUnboxingRequired ? ArgumentListType::VariadicArgList : ArgumentListType::Normal);
}

void Compiler::MessageCallOp :: compileCall(bool found, BuildKey operation, MessageResolution& resolution, int stackSafe, ArgumentsInfo& arguments,
   bool indexedCallMode, bool targetOverridden, ExpressionAttributes mode)
{
   ObjectInfo lenLocal = {};
   ArgumentListType argListType = defineArgListType(mode);

   expr->writeMessageArguments(target, resolution.message, arguments, lenLocal,
      resolution.stackSafeAttr, targetOverridden, found, argListType, stackSafe);

   mssg_t opArg = resolution.message;
   if (argListType == ArgumentListType::SpreadingArgList && callScope.weakOp) {
      // NOTE : for the weak call in spread mode, the index contains the expected message;
      //        cannot be used with a property call 
      opArg = 0;

      expr->calculateMessage(lenLocal, resolution.message);
   }

   expr->compileCallOperation(node, target, callScope.targetRef,
      operation, opArg, indexedCallMode,
      targetOverridden);

   if (isArgUnboxingRequired(argListType)) {
      expr->freeVArgList(lenLocal);
   }
}

// --- Compiler::NestedClass ---

Compiler::NestedClass::NestedClass(Compiler* compiler, Expression& expr, ref_t nestedRef, BuildTreeWriter& writer)
   : CommonHelper(compiler), writer(&writer), scope(&expr.scope, nestedRef, expr.withDebugInfo)
{
}

// --- Compiler::LambdaClosure ---

Compiler::LambdaClosure::LambdaClosure(Compiler* compiler, Expression& expr, ref_t nestedRef, BuildTreeWriter& writer, ref_t parentRef)
   : NestedClass(compiler, expr, nestedRef, writer)
{
   this->scope.expectedRef = parentRef;
   scope.info.header.flags |= elNestedClass;
}

void Compiler::LambdaClosure :: includeMethod(MethodScope& methodScope)
{
   auto m_it = scope.info.methods.getIt(methodScope.message);
   if (!m_it.eof()) {
      (*m_it).inherited = true;
      (*m_it).hints &= ~(ref_t)MethodHint::Abstract;
   }
   else scope.info.methods.add(methodScope.message, methodScope.info);
}

void Compiler::LambdaClosure :: compile(SyntaxNode node)
{
   ref_t parentRef = scope.expectedRef ? scope.expectedRef : scope.info.header.parentRef;

   bool lazyExpression = node == SyntaxKey::LazyOperation;

   writer->newNode(BuildKey::Class, scope.reference);

   NamespaceScope* ns = Scope::getScope<NamespaceScope>(scope, Scope::ScopeLevel::Namespace);
   if (scope.withDebugInfo)
      writer->appendNode(BuildKey::Path, *ns->sourcePath);

   MethodScope methodScope(&scope);
   declareClosureMessage(methodScope, node);

   methodScope.functionMode = true;

   mssg_t multiMethod = /*!lazyExpression && */compiler->defineMultimethod(scope, methodScope.message, false);
   if (multiMethod) {
      methodScope.info.multiMethod = multiMethod;
      if (!methodScope.info.outputRef)
         methodScope.info.outputRef = V_AUTO;
   }
   // try to resolve the output type for the predefined closure type
   else if (scope.expectedRef != 0 && !methodScope.info.outputRef)
      methodScope.info.outputRef = V_AUTO;

   if (lazyExpression) {
      compileExpressionMethod(methodScope, node);
   }
   else {
      compileClosureMethod(methodScope, node);

      // HOTFIX : inject an output type if required or used super class
      if (methodScope.info.outputRef == V_AUTO) {
         methodScope.info.outputRef = scope.moduleScope->buildins.superReference;
      }
      else if (methodScope.info.outputRef == scope.reference) {
         // HOTFIX : special case - if the closure returns itself - replace with a parent
         methodScope.info.outputRef = parentRef;
      }
   }

   if (!lazyExpression) {
      ref_t closureRef = resolveClosure(methodScope.message, methodScope.info.outputRef);
      if (closureRef) {
         if (!compiler->_logic->isCompatible(*scope.moduleScope, { parentRef }, { closureRef }, CompatibleMode::IgnoreNils)) {
            compiler->printErrorWithClassInfo(scope, node, parentRef, closureRef, errIncompatibleClosure);
         }
         else parentRef = closureRef;
      }
      else throw InternalError(errClosureError);
   }
   else parentRef = scope.moduleScope->buildins.lazyExpressionReference;

   compiler->declareClassParent(parentRef, scope, node);
   compiler->generateClassFlags(scope, elNestedClass | elSealed);

   scope.info.attributes.exclude({ 0, ClassAttribute::RuntimeLoadable });

   // handle the abstract flag
   if (test(scope.info.header.flags, elAbstract)) {
      scope.abstractBasedMode = true;
      scope.info.header.flags &= ~elAbstract;
   }

   includeMethod(methodScope);

   mssg_t byRefMethod = (!lazyExpression && methodScope.info.outputRef != 0) ?
      compiler->defineOutRefMethod(scope, methodScope.message, methodScope.info.outputRef, true) : 0;
   if (byRefMethod) {
      compileClosureByRefHandler(methodScope, byRefMethod, node);
   }

   // HOTFIX : closed class already has all required multi-method handlers
   if (multiMethod && !test(scope.info.header.flags, elClosed)) {
      SyntaxTree classTree;
      SyntaxTreeWriter classWriter(classTree);

      // build the class tree
      classWriter.newNode(SyntaxKey::Root);
      classWriter.newNode(SyntaxKey::Class, scope.reference);

      SyntaxNode classNode = classWriter.CurrentNode();
      compiler->injectVirtualMultimethod(classNode, SyntaxKey::Method, scope, scope.reference, scope.info, multiMethod, 0);

      classWriter.closeNode();
      classWriter.closeNode();

      SyntaxNode current = classNode.firstChild();
      while (current != SyntaxKey::None) {
         compiler->generateMethodDeclaration(scope, current, false, false);

         current = current.nextNode();
      }

      compiler->_logic->injectOverloadList(compiler, *scope.moduleScope, scope.info, scope.reference);

      compiler->compileVMT(*writer, scope, classNode);
   }

   // set flags once again
   // NOTE : it should be called after the code compilation to take into consideration outer fields
   compiler->_logic->tweakClassFlags(*scope.moduleScope, scope.reference, scope.info, scope.isClassClass());

   writer->closeNode();

   scope.save();
}

void Compiler::LambdaClosure :: declareClosureMessage(MethodScope& methodScope, SyntaxNode node)
{
   ref_t invokeAction = methodScope.module->mapAction(INVOKE_MESSAGE, 0, false);
   methodScope.message = encodeMessage(invokeAction, 0, FUNCTION_MESSAGE);
   methodScope.closureMode = true;

   TypeInfo outputInfo = {};
   SyntaxNode outputNode = node.findChild(SyntaxKey::ClosureReturnType);
   if (outputNode != SyntaxKey::None) {
      TypeAttributes typeAttr = {};
      outputInfo = compiler->resolveTypeAttribute(scope, outputNode, typeAttr, TAttr::None);

      methodScope.info.outputRef = outputInfo.typeRef;
      methodScope.info.nillableArgs = outputInfo.nillable;
   }

   SyntaxNode argNode = node.findChild(SyntaxKey::Parameter);
   if (argNode != SyntaxKey::None) {
      bool weakMessage = false;
      methodScope.message = declareClosureParameters(methodScope, argNode, weakMessage);

      if (weakMessage && scope.expectedRef != scope.info.header.parentRef) {
         int dummy = 0;
         mssg_t resolvedMessage = compiler->_logic->resolveSingleDispatch(*scope.moduleScope,
            scope.expectedRef, methodScope.message, false, dummy);

         if (resolvedMessage) {
            CheckMethodResult result = {};
            MessagingLogic::checkMethod(*scope.moduleScope, scope.expectedRef, resolvedMessage, result);

            // if explicit output type is not matching the resolved one, ignore it
            if (outputInfo.typeRef && (outputInfo.typeRef != result.outputInfo.typeRef || outputInfo.nillable != result.outputInfo.nillable))
               return;

            // if we can define the strong method signature based on the expected target
            // adjust the message and define the parameter types
            methodScope.message = resolvedMessage;

            methodScope.info.outputRef = result.outputInfo.typeRef;
            if (result.outputInfo.nillable)
               methodScope.info.hints |= (ref_t)MethodHint::Nillable;

            methodScope.info.nillableArgs = result.nillableArgs;

            ref_t signRef = 0;
            scope.module->resolveAction(getAction(methodScope.message), signRef);

            ref_t signArgs[ARG_COUNT];
            size_t signLen = scope.module->resolveSignature(signRef, signArgs);
            auto param_it = methodScope.parameters.start();
            for (size_t i = 0; i < signLen; i++) {
               (*param_it).typeInfo = { signArgs[i] };

               ++param_it;
            }
         }
      }
   }
}

void Compiler::LambdaClosure::compileExpressionMethod(MethodScope& methodScope, SyntaxNode node)
{
   compiler->beginMethod(*writer, methodScope, node, BuildKey::Method, false);

   CodeScope codeScope(&methodScope);

   // new stack frame
   writer->appendNode(BuildKey::OpenFrame);

   // stack should contains current self reference
   // the original message should be restored if it is a generic method
   methodScope.selfLocal = codeScope.newLocal();
   writer->appendNode(BuildKey::Assigning, methodScope.selfLocal);

   compiler->compileRetExpression(*writer, codeScope, node, EAttr::None);

   writer->appendNode(BuildKey::CloseFrame);

   codeScope.syncStack(&methodScope);

   compiler->endMethod(*writer, methodScope);
}

void Compiler::LambdaClosure :: compileClosureByRefHandler(MethodScope& invokerScope, mssg_t byRefHandler, SyntaxNode node)
{
   MethodScope privateScope(&scope);
   privateScope.message = byRefHandler;

   if (!scope.info.methods.exist(byRefHandler)) {
      privateScope.info.nillableArgs = invokerScope.info.nillableArgs;
   }
   else privateScope.info = scope.info.methods.get(byRefHandler);

   privateScope.closureMode = true;
   compiler->declareByRefHandler(privateScope, invokerScope);

   compileClosureMethod(privateScope, node);

   includeMethod(privateScope);
}

void Compiler::LambdaClosure :: compileClosureMethod(MethodScope& methodScope, SyntaxNode node)
{
   ClassScope* classScope = Scope::getScope<ClassScope>(methodScope, Scope::ScopeLevel::Class);

   compiler->beginMethod(*writer, methodScope, node, BuildKey::Method, false);

   if (classScope->withDebugInfo)
      writer->appendNode(BuildKey::ArgumentsInfo);

   CodeScope codeScope(&methodScope);

   SyntaxNode current = node.firstChild(SyntaxKey::MemberMask);
   switch (current.key) {
      case SyntaxKey::CodeBlock:
      case SyntaxKey::ReturnExpression:
         compiler->compileMethodCode(*writer, classScope, methodScope, codeScope, node, false, classScope->withDebugInfo);
         break;
      default:
         break;
   }

   codeScope.syncStack(&methodScope);

   if(classScope->withDebugInfo)
      compiler->injectSpecialArgumentInfo(*writer, methodScope);

   compiler->endMethod(*writer, methodScope);
}

ref_t Compiler::LambdaClosure :: resolveClosure(mssg_t closureMessage, ref_t outputRef)
{
   ref_t signRef = 0;
   scope.module->resolveAction(getAction(closureMessage), signRef);

   int paramCount = getArgCount(closureMessage);

   IdentifierString closureName(scope.module->resolveReference(scope.moduleScope->buildins.closureTemplateReference));
   if (signRef == 0 && (outputRef == 0 || paramCount > 0)) {
      if (paramCount > 0) {
         closureName.appendInt(paramCount);
      }

      if (isWeakReference(*closureName)) {
         return scope.module->mapReference(*closureName, true);
      }
      else return scope.moduleScope->mapFullReference(*closureName, true);
   }
   else {
      ref_t signatures[ARG_COUNT];
      size_t signLen = scope.module->resolveSignature(signRef, signatures);

      List<SyntaxNode> parameters({});

      // HOTFIX : generate a temporal template to pass the type
      SyntaxTree dummyTree;
      SyntaxTreeWriter dummyWriter(dummyTree);
      dummyWriter.newNode(SyntaxKey::Root);

      for (size_t i = 0; i < signLen; i++) {
         dummyWriter.newNode(SyntaxKey::TemplateArg, signatures[i]);
         dummyWriter.newNode(SyntaxKey::Type);

         ustr_t referenceName = scope.moduleScope->module->resolveReference(signatures[i]);
         if (isWeakReference(referenceName)) {
            dummyWriter.appendNode(SyntaxKey::reference, referenceName);
         }
         else dummyWriter.appendNode(SyntaxKey::globalreference, referenceName);

         dummyWriter.closeNode();
         dummyWriter.closeNode();
      }

      if (outputRef) {
         dummyWriter.newNode(SyntaxKey::TemplateArg, outputRef);
         dummyWriter.newNode(SyntaxKey::Type);

         ustr_t referenceName = scope.moduleScope->module->resolveReference(outputRef);
         if (isWeakReference(referenceName)) {
            dummyWriter.appendNode(SyntaxKey::reference, referenceName);
         }
         else dummyWriter.appendNode(SyntaxKey::globalreference, referenceName);

         dummyWriter.closeNode();
         dummyWriter.closeNode();
      }

      dummyWriter.closeNode();

      SyntaxNode current = dummyTree.readRoot().firstChild();
      while (current == SyntaxKey::TemplateArg) {
         parameters.add(current);

         current = current.nextNode();
      }

      closureName.append('#');
      closureName.appendInt(paramCount + 1);

      ref_t templateReference = 0;
      if (isWeakReference(*closureName)) {
         templateReference = scope.module->mapReference(*closureName, true);
      }
      else templateReference = scope.moduleScope->mapFullReference(*closureName, true);

      return compiler->_templateProcessor->generateClassTemplate(*scope.moduleScope,
         templateReference, parameters, false, nullptr);
   }
}

ref_t Compiler::LambdaClosure::declareClosureParameters(MethodScope& methodScope, SyntaxNode argNode, bool& weakMessage)
{
   IdentifierString messageStr;
   pos_t paramCount = 0;
   ref_t signRef = 0;

   bool weakSingature = true;
   bool noSignature = true;
   bool variadicMode = false;
   ref_t flags = FUNCTION_MESSAGE;
   ref_t signatures[ARG_COUNT];
   size_t signatureLen = 0;
   while (argNode == SyntaxKey::Parameter) {
      bool dummy = false;
      compiler->declareParameter(methodScope, argNode, false, false,
         variadicMode, weakSingature, noSignature,
         paramCount, signatures, signatureLen, dummy);

      if (variadicMode)
         flags |= VARIADIC_MESSAGE;

      argNode = argNode.nextNode();
   }

   messageStr.copy(INVOKE_MESSAGE);
   if (!weakSingature && !noSignature) {
      signRef = methodScope.module->mapSignature(signatures, signatureLen, false);

      weakMessage = false;
   }
   else weakMessage = true;

   ref_t actionRef = methodScope.moduleScope->module->mapAction(*messageStr, signRef, false);

   return encodeMessage(actionRef, paramCount, flags);
}

DISABLE_WARNING_POP
