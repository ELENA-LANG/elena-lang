//---------------------------------------------------------------------------
//		E L E N A   P r o j e c t:  ELENA Compiler
//
//		This file contains ELENA compiler logic class.
//
//                                             (C)2021-2026, by Aleksey Rakov
//---------------------------------------------------------------------------

#ifndef COMPILERLOGIC_H
#define COMPILERLOGIC_H

#include "buildtree.h"
#include "clicommon.h"

namespace elena_lang
{
   DISABLE_WARNING_PUSH
   DISABLE_WARNING_UNINITIALIZED_FIELD

   enum class CompatibleMode : int
   {
      None = 0,
      IgnoreNils = 1,
      CheckElement = 2,
   };

   struct CheckMethodResult
   {
      bool        retrieveGetter;
      bool        retrieveSetter;

      mssg_t      message;
      ref_t       kind;
      TypeInfo    outputInfo;
      ref_t       constRef;
      Visibility  visibility;
      bool        stackSafe;
      bool        withVariadicDispatcher;
      bool        withCustomDispatcher;
      bool        throwOp;
      bool        checkNillableArgs;
      int         nillableArgs;
      mssg_t      byRefHandler;
      int         getterFieldOffset;
      ref_t       inlineExprRef;

      CheckMethodResult() = default;
   };

   struct TypeAttributes
   {
      bool variadicOne;
      bool variableOne;
      bool byRefOne;
      bool outRefOne;
      bool mssgNameLiteral;
      bool newOp;
      bool classOne;
      bool typecastOne;
      bool constOne;

      bool isNonempty() const
      {
         return variableOne || variadicOne || byRefOne || outRefOne || mssgNameLiteral || newOp || typecastOne || constOne;
      }
   };

   DISABLE_WARNING_POP

   struct VirtualMethodInfo
   {
      mssg_t    message;
      TypeInfo  outputType;
      int       nillableArgs;

      VirtualMethodInfo()
         : message(0), outputType({}), nillableArgs(0)
      {
      }

      VirtualMethodInfo(mssg_t value1, TypeInfo value2, int nillableArgs)
         : message(value1), outputType(value2), nillableArgs(nillableArgs)
      {
      }
   }; 

   typedef CachedList<VirtualMethodInfo, 10> VirtualMethods;

   inline pos_t OpHashRule(int id)
   {
      return id;
   }

   // --- CompilerLogic ---
   class CompilerLogic
   {
   public:
      struct Op
      {
         int      operatorId;
         BuildKey operation;

         ref_t    loperand;
         ref_t    roperand;
         ref_t    ioperand;
         ref_t    output;
      };

      struct ConversionOp
      {
         ref_t targetTypeRef;
         ref_t sourceTypeRef;
         ref_t op;
      };

      typedef HashTable<int, Op, OpHashRule, MAX_OPERATOR_ID> OperationMap;

   private:
      OperationMap _operations;

      ref_t generateOverloadList(CompilerBase* compiler, ModuleScopeBase& scope, MethodHint targetType, ClassInfo::MethodMap& methods,
         mssg_t message, void* param, ref_t(*resolve)(void*, ref_t));

      void loadOperations();

      static ref_t getFlags(ModuleScopeBase& scope, ref_t reference);

   public:
      BuildKey resolveOp(ModuleScopeBase& scope, int operatorId, bool unwrapTarget, ref_t* arguments, size_t length, ref_t& outputRef);
      BuildKey resolveNewOp(ModuleScopeBase& scope, ref_t loperand, ref_t* arguments, pos_t length);

      static bool defineClassInfo(ModuleScopeBase& scope, ClassInfo& info, ref_t reference, bool headerOnly = false, bool fieldsOnly = false);

      ref_t getClassClassRef(ModuleScopeBase& scope, ref_t targetRef);

      SizeInfo defineStructSize(ClassInfo& info);
      SizeInfo defineStructSize(ModuleScopeBase& scope, ref_t reference);
      ref_t definePrimitiveArray(ModuleScopeBase& scope, ref_t elementRef, bool structOne);

      bool validateTemplateAttribute(ref_t attribute, Visibility& visibility, TemplateType& type);
      bool validateSymbolAttribute(ref_t attribute, Visibility& visibility, bool& constant, SymbolKind& symbolKind);
      bool validateClassAttribute(ref_t attribute, ref_t& flags, Visibility& visibility, bool& externalOp);
      bool validateFieldAttribute(ref_t attribute, FieldAttributes& attrs);
      bool validateMethodAttribute(ref_t attribute, ref_t& hint, ref_t& extra_hint, bool& explicitMode);
      bool validateImplicitMethodAttribute(ref_t attribute, ref_t& hint);
      bool validateDictionaryAttribute(ref_t attribute, TypeInfo& dictionaryTypeInfo, bool& superMode);
      bool validateExpressionAttribute(ref_t attrValue, ExpressionAttributes& attrs);
      bool validateArgumentAttribute(ref_t attrValue, TypeAttributes& attributes);
      bool validateTypeScopeAttribute(ref_t attrValue, TypeAttributes& attributes);
      bool validateIncludeAttribute(ref_t attrValue, bool& textBlock);
      bool validateResendAttribute(ref_t attrValue, bool& superMode);

      bool validateAutoType(ModuleScopeBase& scope, TypeInfo& typeInfo);

      bool isTryDispatchAllowed(ModuleScopeBase& scope, mssg_t message);
      mssg_t defineTryDispatcher(ModuleScopeBase& scope/*, mssg_t message*/);

      static bool isRole(ref_t flags);
      static bool isAbstract(ref_t flags);
      static bool isReadOnly(ref_t flags);
      static bool withVariadicsMethods(ref_t flags);

      bool isNumericData(ref_t flags);

      bool isReadOnly(ModuleScopeBase& scope, ref_t reference);

      bool isDynamic(ModuleScopeBase& scope, ref_t reference);
      bool isDynamic(ref_t flags);
      static bool isEmbeddableArray(ref_t flags);
      static bool isEmbeddableArray(ModuleScopeBase& scope, ref_t reference);

      static bool isEmbeddableStruct(ref_t flags);
      static bool isEmbeddableStruct(ModuleScopeBase& scope, TypeInfo typeInfo);

      static bool isEmbeddableAndReadOnly(ModuleScopeBase& scope, TypeInfo typeInfo);
      static bool isEmbeddableAndReadOnly(ref_t flags);
      static bool isEmbeddable(ModuleScopeBase& scope, TypeInfo typeInfo);
      static bool isEmbeddable(ref_t flags);

      bool isWrapper(ModuleScopeBase& scope, ref_t reference);
      bool isWrapper(ref_t flags);

      static bool isStacksafeArg(ModuleScopeBase& scope, ref_t reference);
      static bool isStacksafeArg(ref_t flags);

      bool isClosedClass(ref_t flags);
      bool isClosedClass(ModuleScopeBase& scope, ref_t reference);
      bool isSealedClass(ref_t flags);
      bool isSealedClass(ModuleScopeBase& scope, ref_t reference);

      bool isMultiMethod(/*ClassInfo& info, */MethodInfo& methodInfo);

      bool isValidOp(int operatorId, const int* validOperators, size_t len);

      bool isNumericType(ModuleScopeBase& scope, ref_t& reference);

      ref_t retrievePrimitiveType(ModuleScopeBase& scope, ref_t reference);
      ref_t retrieveElementRef(ModuleScopeBase& scope, ref_t reference);

      TypeInfo retrieveInnerField(ModuleScopeBase& scope, ref_t reference);

      void tweakClassFlags(ModuleScopeBase& scope, ref_t classRef, ClassInfo& info, bool classClassMode);
      void tweakPrimitiveClassFlags(ClassInfo& info, ref_t classRef);

      bool validateMessage(ModuleScopeBase& scope, ref_t hints, mssg_t message);
      void validateClassDeclaration(ModuleScopeBase& scope, ErrorProcessorBase* errorProcessor, ClassInfo& info,
         bool& emptyStructure, bool& dispatcherNotAllowed, bool& withAbstractMethods, mssg_t& mixedUpVariadicMessage);

      void writeAttributeMapEntry(MemoryBase* section, ustr_t key, int value);
      void writeAttributeMapEntry(MemoryBase* section, ustr_t key, ustr_t value);

      void writeArrayEntry(MemoryBase* section, ref_t reference);
      void writeArrayReference(MemoryBase* section, ref_t reference);

      void writeTypeMapEntry(MemoryBase* section, ustr_t key, ref_t reference);

      //void writeDeclDictionaryEntry(MemoryBase* section, ustr_t key, ref_t reference);
      //bool readDeclDictionary(ModuleBase* module, MemoryBase* section, ReferenceMap& map, ModuleScopeBase* scope);

      void writeExtMessageEntry(MemoryBase* section, ref_t extRef, mssg_t message, mssg_t strongMessage);
      void writeExtMessageEntry(MemoryBase* section, mssg_t message, ustr_t pattern);
      bool readExtMessageEntry(ModuleBase* module, MemoryBase* section, ExtensionMap& map, 
         ExtensionTemplateMap& extensionTemplates, ModuleScopeBase* scope);

      static bool isCompatible(ModuleScopeBase& scope, TypeInfo targetInfo, TypeInfo sourceInfo, CompatibleMode mode);
      static bool isArrayElementCompatible(ModuleScopeBase& scope, TypeInfo targetInfo, TypeInfo sourceInfo);
      static bool isPrimitiveExternalArg(ModuleScopeBase& scope, TypeInfo argTypeInfo);
      static bool isPrimitiveCompatible(ModuleScopeBase& scope, TypeInfo target, TypeInfo source, CompatibleMode mode);
      bool isTemplateCompatible(ModuleScopeBase& scope, ref_t targetRef, ref_t sourceRef, bool weakCompatible);

      mssg_t retrieveImplicitConstructor(ModuleScopeBase& scope, ref_t targetRef, ref_t signRef, 
         pos_t signLen, int& stackSafeAttrs);

      mssg_t retrieveDynamicConvertor(ModuleScopeBase& scope, ref_t targetRef);

      ConversionRoutine retrieveConversionRoutine(CompilerBase* compiler, ModuleScopeBase& scope,
         ref_t targetRef, TypeInfo sourceInfo, bool directConversion, bool allowNonStructBoxing);

      mssg_t resolveSingleDispatch(ModuleScopeBase& scope, ref_t reference, ref_t weakMessage, bool selfCall, int& nillableArgs);
      mssg_t resolveFunctionSingleDispatch(ModuleScopeBase& scope, ref_t reference/*, int& nillableArgs*/);

      void injectOverloadList(CompilerBase* compiler, ModuleScopeBase& scope, ClassInfo& info, ref_t classRef);
      void injectMethodOverloadList(CompilerBase* compiler, ModuleScopeBase& scope, MethodHint callType,
         mssg_t message, ClassInfo::MethodMap& methods, ClassAttributes& attributes,
         void* param, ref_t(*resolve)(void*, ref_t), ClassAttribute attribute);

      bool isNeedVerification(ClassInfo& info, VirtualMethodList& implicitMultimethods);
      bool verifyMultimethod(ModuleScopeBase& scope, ClassInfo& info, mssg_t message);

      bool validateDispatcherType(ClassInfo& classInfo);

      virtual ref_t resolveExtensionTemplate(ModuleScopeBase& scope, CompilerBase* compiler, ustr_t pattern,
         ref_t signatureRef, /*ustr_t ns, */ExtensionMap* outerExtensionList);
      virtual ref_t resolveExtensionTemplateByTemplateArgs(ModuleScopeBase& scope, CompilerBase* compiler, ustr_t pattern, 
         /*ustr_t ns, */size_t argumentLen, ref_t* arguments, ExtensionMap* outerExtensionList);

      ref_t resolveStaticMethodOrigin(ModuleScopeBase& scope, ref_t targetRef, mssg_t staticMethod);

      bool isValidType(ModuleScopeBase& scope, ref_t classReference, bool ignoreUndeclared);

      pos_t definePadding(ModuleScopeBase& scope, pos_t offset, pos_t size);

      static bool isPrimitiveArrRef(ref_t reference)
      {
         switch (reference) {
            case V_OBJARRAY:
            case V_INT32ARRAY:
            case V_INT16ARRAY:
            case V_INT8ARRAY:
            case V_UINT8ARRAY:
            case V_FLOAT64ARRAY:
            case V_FLOAT32ARRAY:
            case V_BINARYARRAY:
               return true;
            default:
               return false;
         }
      }

      bool isLessAccessible(ModuleScopeBase& scope, Visibility sourceVisibility, ref_t targetRef);

      void generateVirtualDispatchMethod(ModuleScopeBase& scope, ref_t parentRef, VirtualMethods& methods);

      static void retrieveTemplateNs(ModuleScopeBase& scope, ref_t reference, ReferenceProperName& templateName)
      {
         templateName.copyName(scope.resolveFullName(reference));

         size_t index = (*templateName).find('#');
         templateName.cut(index, templateName.length() - index);
         index = (*templateName).findLast('@');
         templateName.cut(index, templateName.length() - index);
         templateName.replaceAll('@', '\'', 0);
      }

      static bool isTemplateInternalOp(ModuleScopeBase& scope, ref_t reference1, ref_t reference2)
      {
         // if it is the same class - an internal operation is allowed
         if (reference1 == reference2)
            return true;

         // retrive the template namespace
         ReferenceProperName templateNs;
         retrieveTemplateNs(scope, reference1, templateNs);

         if (isTemplateReference(scope.module->resolveReference(reference2))) {
            ReferenceProperName templateNs2;
            retrieveTemplateNs(scope, reference2, templateNs2);

            return (*templateNs).compare(*templateNs2);
         }
         else {
            NamespaceString referenceNs(scope.resolveFullName(reference2));

            return (*templateNs).compare(*referenceNs);
         }
      }
      static bool isInternalOp(ModuleScopeBase& scope, ref_t reference)
      {
         ustr_t referenceName = scope.resolveFullName(reference);
         if (isWeakReference(referenceName)) {
            return true;
         }
         else {
            auto refInfo = scope.getModule(referenceName, true);

            return refInfo.module == scope.module;
         }
      }

      CompilerLogic()
         : _operations({})
      {
         loadOperations();
      }

      static bool readAttributeMap(MemoryBase* section, ReferenceMap& map);
      static bool readTypeMap(ModuleBase* module, MemoryBase* section, ReferenceMap& map, ModuleScopeBase* scope);

      static bool loadMetaData(ModuleScopeBase* moduleScope, ustr_t aliasName, ustr_t nsName);

      static Visibility getVisibility(ustr_t name)
      {
         if (name.findStr(PRIVATE_PREFIX_NS) != NOTFOUND_POS)
            return Visibility::Private;

         if (name.findStr(INTERNAL_PREFIX_NS) != NOTFOUND_POS)
            return Visibility::Internal;

         return Visibility::Public;
      }

      static ustr_t getVisibilityPrefix(Visibility visibility)
      {
         switch (visibility) {
            case Visibility::Internal:
               return INTERNAL_PREFIX_NS;
            case Visibility::Private:
               return PRIVATE_PREFIX_NS;
            default:
               return "'";
         }
      }

      static ref_t loadClassInfo(ClassInfo& info, ModuleInfo& moduleInfo, 
         ModuleBase* target, bool headerOnly, bool fieldsOnly);

      static void importClassInfo(ClassInfo& copy, ClassInfo& target, ModuleBase* exporter, 
         ModuleBase* importer, bool headerOnly, bool inheritMode/*,bool ignoreFields*/);

      static bool isSealedMethod(mssg_t message, MethodInfo& info)
      {
         return test(message, STATIC_MESSAGE) || MethodInfo::checkType(info, MethodHint::Sealed);
      }

      static CompilerLogic* getInstance()
      {
         static CompilerLogic instance;

         return &instance;
      }
   };

   struct MessagingScope
   {
      MessageCallContext context;
      ref_t              targetRef;
      bool               weakOp;
      bool               isSelfCall;
      bool               isSuperCall;
      bool               isClassClassOperation;

      bool               ignoreVariadics;
      bool               ignoreExtensions;
   };

   class MessagingOperator
   {
   public:
      virtual ref_t resolveStrongType(TypeInfo typeInfo, bool declarationMode) = 0;

      virtual bool getScopeClassInfo(ref_t& flags, ref_t& classRef) = 0;

      virtual ref_t mapExtension(ref_t targetRef, MessageCallContext& context, mssg_t& message, int& resolvedStackSafeAttr) = 0;
   };

   // --- MessagingLogic ---
   class MessagingLogic
   {
      static void setSignatureStacksafe(ModuleScopeBase& scope, ModuleBase* targetModule,
         ref_t targetSignature, int& stackSafeAttr);

      static bool isSignatureCompatible(ModuleScopeBase& scope, ref_t targetSignature, ref_t* sourceSignatures, size_t sourceLen);
      static bool isSignatureCompatible(ModuleScopeBase& scope, ModuleBase* targetModule, ref_t targetSignature,
         ref_t* sourceSignatures, size_t sourceLen);

   public:
      static ref_t defineByRefSignature(ModuleScopeBase& scope, ref_t signRef, ref_t resultRef);

      static bool isSignatureCompatible(ModuleScopeBase& scope, mssg_t targetMessage, mssg_t sourceMessage);

      static void setSignatureStacksafe(ModuleScopeBase& scope, ref_t targetSignature, int& stackSafeAttr);

      static bool isMessageCompatibleWithSignature(ModuleScopeBase& scope, ref_t targetRef,
         mssg_t targetMessage, ref_t* sourceSignature, size_t len, int& stackSafeAttr);

      // check if internal / protected / private / public message is declared
      static bool isMessageSupported(ClassInfo& info, mssg_t message, CheckMethodResult& result);
      static bool isMessageSupported(ClassInfo& info, mssg_t message);

      static bool checkMethod(ClassInfo& info, mssg_t message, CheckMethodResult& result);
      static bool checkMethod(ModuleScopeBase& scope, ref_t reference, mssg_t message, CheckMethodResult& result);

      static mssg_t resolveVariadicMessage(ModuleScopeBase& scope, mssg_t message);
      static bool resolveCallType(ModuleScopeBase& scope, ref_t classRef, mssg_t message,
         CheckMethodResult& result);

      static mssg_t retrieveByRefHandler(ModuleScopeBase& scope, ref_t reference, mssg_t message);

      static mssg_t resolveMultimethod(ModuleScopeBase& scope, mssg_t weakMessage, ref_t targetRef,
         ref_t implicitSignatureRef, int& stackSafeAttr, bool selfCall);

      static bool resolveAndValidate(MessagingOperator& op, ModuleScopeBase& scope, MessagingScope& opScope,
         CheckMethodResult& result, bool weakCall, bool allowPrivateCall);
      static bool checkCallValidity(MessagingOperator& op, ModuleScopeBase& scope, MessagingScope& opScope,
         CheckMethodResult& result, bool allowPrivateCall);

      static MessageResolution resolveMessageAtCompileTime(MessagingOperator& op, ModuleScopeBase& scope, MessagingScope& opScope,
         bool checkByRefHandler);

      static MessageResolution resolveByRefHandler(MessagingOperator& op, ModuleScopeBase& scope, MessagingScope& opScope,
         TypeInfo expectedType);
   };
}

#endif // COMPILERLOGIC_H