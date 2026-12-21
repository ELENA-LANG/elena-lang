//---------------------------------------------------------------------------
//		E L E N A   P r o j e c t:  ELENA Compiler
//
//		This file contains ELENA compiler class.
//
//                                             (C)2021-2026, by Aleksey Rakov
//---------------------------------------------------------------------------

#ifndef COMPILER_H
#define COMPILER_H

#include "clicommon.h"
#include "buildtree.h"
#include "syntaxtree.h"
#include "compilerlogic.h"

namespace elena_lang
{
   enum class ObjectKind
   {
      Unknown = 0,

      AttributeDictionary, // meta symbols
      StringDictionary,
      TypeDictionary,
      TypeList,
      DistributedTypeList,

      MetaConstant,
      StringLiteral,
      WideStringLiteral,
      CharacterLiteral,
      IntLiteral,
      LongLiteral,
      Float64Literal,
      Float32Literal,
      ConstantLiteral,
      MssgNameLiteral,
      PropertyNameLiteral,
      MssgLiteral,
      ExtMssgLiteral,
      Template,
      Nil,
      Default,
      Terminator,
      Symbol,
      Class,
      ClassSelf,
      // NOTE : used for the constructor resend operation
      // it is a message self argument
      ConstructorSelf,
      Method,
      Object,
      Singleton,
      InternalProcedure,
      Param,
      ParamReference,
      VArgParam,
      ParamAddress,
      ByRefParam,
      ByRefParamAddress,
      OutParam,
      OutParamAddress,
      Local,
      LocalReference,
      RefLocal,
      TempLocal,
      SelfLocal,
      SuperLocal,
      ReadOnlySelfLocal,
      LocalAddress,
      TempLocalAddress,
      SelfBoxableLocal, // the argument can be stack allocated
      ExternLibrary,
      Extern,
      FloatExtern,
      NewVariable,
      ReadOnlyFieldAddress,
      FieldAddress,
      ReadOnlyField,
      Field,
      Outer,
      OuterField,
      OuterSelf,
      Closure,
      Extension,
      ConstantRole,
      ClassConstant,
      Constant,
      ConstArray,
      SelfName,
      SelfPackage,
      MethodName,
      FieldName,
      SymbolName,
      StaticField,
      StaticThreadField,
      StaticConstField,
      ClassStaticConstField,
      Wrapper,
      ContextInfo,
      ClassPropertyInfo,
      MemberInfo,
      LocalField,
      ConstGetter,  // key = value constant
      InternalCallback,
      ProjectInfo,
      ProjectConstants,
      ProjectVariable,
      ExternalVar,
      Shortcut,
      EncapseField,  // the internal field, used for direct access to the field
      EncapseFieldAddress,
   };

   enum TargetMode
   {
      None,
      Probe,
      External,
      CreatingArray,
      Creating,
      Casting,
      UnboxingRequired,
      RefUnboxingRequired,
      LocalAddressUnboxingRequired,
      LocalUnboxingRequired,
      ArrayContent,
      UnboxingVarArgument,
      UnboxingAndTypecastingVarArgument,
      BoxingPtr,
      Conditional,
      ConditionalUnboxingRequired,
      Weak,
      ThrowOp,
      StackAllocated,
      ReferenceOp
   };

   enum class TrackingMode
   {
      None = 0,
      Captched,
      Updated
   };

   enum DeclResult : int
   {
      Success = 0,
      Duplicate = 1,
      Illegal = 2
   };

   enum class CodeFlowMode
   {
      Normal   = 0,
      TryCatch = 1,
      Alt      = 2
   };

   enum class DeclarationError
   {
      None = 0,
      Hint,
      Duplicate,
      Type,
      Operation,
      HiddenLocal,
      HiddenField
   };

   enum class ArgumentListType : int
   {
      Normal = 0,
      VariadicArgList = 1,
      VariadicArgListWithTypecasting = 2,
      SpreadingArgList = 3,
   };

   struct ObjectInfo
   {
      ObjectKind kind;
      TypeInfo   typeInfo;
      union
      {
         ref_t   reference;
         int     argument;
      };
      int        extra;
      TargetMode mode;

      bool operator ==(ObjectInfo& val) const
      {
         return (this->kind == val.kind && this->reference == val.reference && this->typeInfo == val.typeInfo);
      }

      bool operator !=(ObjectInfo& val) const
      {
         return !(*this == val);
      }

      ObjectInfo()
      {
         kind = ObjectKind::Unknown;
         typeInfo = {};
         reference = 0;
         extra = 0;
         mode = TargetMode::None;
      }
      ObjectInfo(ObjectKind kind)
      {
         this->kind = kind;
         typeInfo = {};
         this->reference = 0;
         this->extra = 0;
         mode = TargetMode::None;
      }
      ObjectInfo(ObjectKind kind, ref_t reference)
      {
         this->kind = kind;
         this->typeInfo = {};
         this->reference = reference;
         this->extra = 0;
         mode = TargetMode::None;
      }
      ObjectInfo(ObjectKind kind, TypeInfo typeInfo, ref_t reference)
      {
         this->kind = kind;
         this->typeInfo = typeInfo;
         this->reference = reference;
         this->extra = 0;
         mode = TargetMode::None;
      }
      ObjectInfo(ObjectKind kind, TypeInfo typeInfo, int value)
      {
         this->kind = kind;
         this->typeInfo = typeInfo;
         this->argument = value;
         this->extra = 0;
         mode = TargetMode::None;
      }
      ObjectInfo(ObjectKind kind, TypeInfo typeInfo, ref_t reference, ref_t extra)
      {
         this->kind = kind;
         this->typeInfo = typeInfo;
         this->reference = reference;
         this->extra = (int)extra;
         mode = TargetMode::None;
      }
      ObjectInfo(ObjectKind kind, TypeInfo typeInfo, int argument, ref_t extra)
      {
         this->kind = kind;
         this->typeInfo = typeInfo;
         this->reference = argument;
         this->extra = (int)extra;
         mode = TargetMode::None;
      }
      ObjectInfo(ObjectKind kind, TypeInfo typeInfo, ref_t reference, int extra)
      {
         this->kind = kind;
         this->typeInfo = typeInfo;
         this->reference = reference;
         this->extra = extra;
         mode = TargetMode::None;
      }
      ObjectInfo(ObjectKind kind, TypeInfo typeInfo, int argument, int extra)
      {
         this->kind = kind;
         this->typeInfo = typeInfo;
         this->argument = argument;
         this->extra = extra;
         mode = TargetMode::None;
      }
      ObjectInfo(ObjectKind kind, TypeInfo typeInfo, int argument, TargetMode mode)
      {
         this->kind = kind;
         this->typeInfo = typeInfo;
         this->argument = argument;
         this->extra = 0;
         this->mode = mode;
      }
      ObjectInfo(ObjectKind kind, TypeInfo typeInfo, ref_t reference, TargetMode mode)
      {
         this->kind = kind;
         this->typeInfo = typeInfo;
         this->reference = reference;
         this->extra = 0;
         this->mode = mode;
      }
      ObjectInfo(ObjectKind kind, TypeInfo typeInfo, ref_t reference, int extra, TargetMode mode)
      {
         this->kind = kind;
         this->typeInfo = typeInfo;
         this->reference = reference;
         this->extra = extra;
         this->mode = mode;
      }
      ObjectInfo(ObjectKind kind, TypeInfo typeInfo, int argument, int extra, TargetMode mode)
      {
         this->kind = kind;
         this->typeInfo = typeInfo;
         this->argument = argument;
         this->extra = extra;
         this->mode = mode;
      }
   };

   struct ObjectTrackingInfo
   {
      TypeInfo     typeInfo;
      TrackingMode mode;

      ObjectTrackingInfo()
         : typeInfo({}), mode(TrackingMode::None)
      {         
      }
      ObjectTrackingInfo(TypeInfo typeInfo, TrackingMode mode)
         : typeInfo(typeInfo), mode(mode)
      {

      }
   };

   typedef Pair<ObjectKind, ref_t, ObjectKind::Unknown, 0>                                   ObjectKey;
   typedef MemoryMap<ObjectKey, ObjectInfo, Map_StoreKey<ObjectKey>, Map_GetKey<ObjectKey>>  ObjectKeyMap;
   typedef Map<ObjectKey, ObjectTrackingInfo>                                                ObjectTrackingMap;
   typedef CachedList<TypeInfo, 4>                                                           TemplateTypeList;

   typedef Map<ustr_t, ObjectInfo, allocUStr, freeUStr>                                      ShortcutMap;

   struct Parameter
   {
      int      offset;
      TypeInfo typeInfo;
      int      size;
      bool     unassigned;

      Parameter()
      {
         offset = -1;
         typeInfo = {};
         size = 0;
         unassigned = false;
      }
      Parameter(int offset)
      {
         this->offset = offset;
         typeInfo = {};
         this->size = 0;
         this->unassigned = false;
      }
      Parameter(int offset, TypeInfo typeInfo)
      {
         this->offset = offset;
         this->typeInfo = typeInfo;
         this->size = 0;
         this->unassigned = false;
      }
      Parameter(int offset, TypeInfo typeInfo, int size)
      {
         this->offset = offset;
         this->typeInfo = typeInfo;
         this->size = size;
         this->unassigned = false;
      }
      Parameter(int offset, TypeInfo typeInfo, int size, bool unassigned)
      {
         this->offset = offset;
         this->typeInfo = typeInfo;
         this->size = size;
         this->unassigned = unassigned;
      }
   };

   typedef CachedList<ObjectInfo, 5> ArgumentsInfo;
   typedef CachedList<ref_t, 5>      TypeList;

   // --- Interpreter ---
   class Interpreter
   {
      ModuleScopeBase* _scope;
      CompilerLogic*   _logic;

      bool defineClassMetaProperty(ref_t classRef, ref_t& propValue);

      void setAttributeMapValue(ref_t dictionaryRef, ustr_t key, int value);
      void setAttributeMapValue(ref_t dictionaryRef, ustr_t key, ustr_t value);
      void setTypeMapValue(ref_t dictionaryRef, ustr_t key, ref_t reference);

      void addTypeListItem(ref_t dictionaryRef, ref_t symbolRef, ref_t mask);
      void addConstArrayItem(ref_t dictionaryRef, ref_t item, ref_t mask);
      void addIntArrayItem(ref_t dictionaryRef, int value);
      void addByteArrayItem(ref_t dictionaryRef, int value);
      void addWordArrayItem(ref_t dictionaryRef, int value);
      void addLongArrayItem(ref_t dictionaryRef, long long value);
      void addFloat64ArrayItem(ref_t dictionaryRef, double value);
      void addFloat32ArrayItem(ref_t dictionaryRef, float value);
      void addMssgNameArrayItem(ref_t dictionaryRef, ref_t constRef);

      bool evalDictionaryOp(ref_t operator_id, ArgumentsInfo& args);

      bool evalObjArrayOp(ref_t operator_id, ArgumentsInfo& args);
      bool evalDeclOp(ref_t operator_id, ArgumentsInfo& args, ObjectInfo& retVal);
      bool evalIntOp(ref_t operator_id, ArgumentsInfo& args, ObjectInfo& retVal);
      bool evalIntCondOp(ref_t operator_id, ArgumentsInfo& args, ObjectInfo& retVal);
      bool evalMetaPropOp(ref_t operator_id, ArgumentsInfo& args, ObjectInfo& retVal);
      bool evalRealOp(ref_t operator_id, ArgumentsInfo& args, ObjectInfo& retVal);
      bool evalProjectInfoOp(ref_t operator_id, ArgumentsInfo& args, ObjectInfo& retVal);
      bool evalClassPropCondOp(ref_t operator_id, ArgumentsInfo& args, ObjectInfo& retVal);

   public:
      ObjectInfo mapStringConstant(ustr_t s);
      ObjectInfo mapWideStringConstant(ustr_t s);

      bool eval(BuildKey key, ref_t operator_id, ArgumentsInfo& args, ObjectInfo& retVal);
      bool evalBoolOp(ref_t operator_id, ArgumentsInfo& args, ObjectInfo& retVal);

      ObjectInfo createConstCollection(ref_t arrayRef, ref_t typeRef, ArgumentsInfo& args, bool byValue, int elementSize = 0);

      void copyConstCollection(ref_t sourRef, ref_t destRef, bool byValue);

      Interpreter(ModuleScopeBase* scope, CompilerLogic* logic);
   };

   // --- Compiler ---
   class Compiler : public CompilerBase
   {
   public:
      typedef MemoryMap<ustr_t, Parameter, Map_StoreUStrAligned4, Map_GetUStr>  LocalMap;

      // InheritResult
      enum class InheritResult
      {
         irNone = 0,
         irSuccessfull,
         irUnsuccessfull,
         irSealed,
         //irInvalid,
   //      irObsolete
      };

      struct Scope
      {
         enum class ScopeLevel
         {
            Namespace,
            Template,
            Symbol,
            Class,
            OwnerClass,
            ClassClass,
            Statemachine,
            Method,
            Field,
            Code,
            Expr,
            Shortcut,
            Meta
         };

         ModuleBase*      module;
         ModuleScopeBase* moduleScope;
         Scope*           parent;
         CompilerLogic*   compilerLogic;

         virtual Scope* getScope(ScopeLevel level)
         {
            if (parent) {
               return parent->getScope(level);
            }
            else {
               return nullptr;
            }
         }

         virtual void markAsAssigned(ObjectInfo/* object*/) {}

         virtual void raiseError(int message, SyntaxNode terminal)
         {
            parent->raiseError(message, terminal);
         }
         virtual void raiseError(int message, SyntaxNode terminal, ustr_t arg)
         {
            parent->raiseError(message, terminal, arg);
         }
         virtual void raiseWarning(int level, int message, SyntaxNode terminal)
         {
            parent->raiseWarning(level, message, terminal);
         }
         virtual void raiseWarning(int level, int message, SyntaxNode terminal, ustr_t arg)
         {
            parent->raiseWarning(level, message, terminal, arg);
         }

         virtual ref_t mapNewIdentifier(ustr_t identifier, Visibility visibility)
         {
            return parent->mapNewIdentifier(identifier, visibility);
         }

         virtual ObjectInfo mapIdentifier(ustr_t identifier, bool referenceOne, ExpressionAttribute attr)
         {
            if (parent) {
               return parent->mapIdentifier(identifier, referenceOne, attr);
            }
            else return {};
         }

         virtual ObjectInfo newShortcut(ustr_t identifier)
         {
            if (parent) {
               return parent->newShortcut(identifier);
            }
            else return {};
         }

         virtual ObjectInfo mapArgument(ustr_t identifier)
         {
            if (parent) {
               return parent->mapArgument(identifier);
            }
            else return {};
         }
         virtual ObjectInfo mapMember(ustr_t)
         {
            return {};
         }
         virtual ObjectInfo mapGlobal(ustr_t, ExpressionAttribute = ExpressionAttribute::None)
         {
            return {};
         }
         virtual ObjectInfo mapType(SyntaxKey type, ustr_t identifier, TypeResolveMode mode)
         {
            if (parent) {
               return parent->mapType(type, identifier, mode);
            }
            else return {};
         }

         virtual ObjectInfo mapDictionary(ustr_t identifier, bool referenceOne, ExpressionAttribute mode)
         {
            if (parent) {
               return parent->mapDictionary(identifier, referenceOne, mode);
            }
            else return {};
         }

         virtual bool resolveAutoType(ObjectInfo& info, TypeInfo typeInfo, int size, int extra)
         {
            if (parent) {
               return parent->resolveAutoType(info, typeInfo, size, extra);
            }
            else return false;
         }

         virtual bool resolveAutoOutput(TypeInfo typeInfo)
         {
            if (parent) {
               return parent->resolveAutoOutput(typeInfo);
            }
            else return false;
         }

         virtual bool checkFlowMode(CodeFlowMode mode)
         {
            if (parent) {
               return parent->checkFlowMode(mode);
            }
            else return false;
         }

         template<class T> static T* getScope(Scope& scope, ScopeLevel level)
         {
            T* targetScope = (T*)scope.getScope(level);

            return targetScope;
         }

         Scope(Scope* parent)
         {
            this->parent = parent;
            if (parent) {
               this->module = parent->module;
               this->moduleScope = parent->moduleScope;
               this->compilerLogic = parent->compilerLogic;
            }
            else {
               this->module = nullptr;
               this->moduleScope = nullptr;
               this->compilerLogic = nullptr;
            }
         }
      };

      struct ShortcutScope : Scope
      {
         ObjectInfo shortcutInfo;

         Scope* getScope(ScopeLevel level) override
         {
            if (level == ScopeLevel::Shortcut) {
               return this;
            }
            else return Scope::getScope(level);
         }

         ShortcutScope(Scope* parent, ObjectInfo info)
            : Scope(parent), shortcutInfo(info)
         {

         }
      };

      struct NamespaceScope : Scope
      {
         ReferenceName        nsName;
         IdentifierString     sourcePath;

         // shortcuts
         ShortcutMap          shortcuts;
         // forward declarations
         ForwardMap           forwards;
         // imported namespaces
         IdentifierList       importedNs;
         // extensions
         ExtensionMap         extensions;
         ExtensionTemplateMap extensionTemplates;
         ResolvedMap          extensionTargets;
         ResolvedMap          extensionDispatchers;
         ExtensionMap         declaredExtensions;

         // COMPILER MAGIC : used for extension template compilation
         ExtensionMap*        outerExtensionList;

         Map<ref_t, int>      intConstants;

         Visibility           defaultVisibility;

         ErrorProcessor*      errorProcessor;

         Scope* getScope(ScopeLevel level) override
         {
            if (level == ScopeLevel::Namespace) {
               return this;
            }
            else return Scope::getScope(level);
         }

         void addExtension(mssg_t message, ref_t extRef, mssg_t strongMessage);

         ref_t resolveExtensionTarget(ref_t reference);

         void raiseError(int message, SyntaxNode terminal) override;
         void raiseError(int message, SyntaxNode terminal, ustr_t arg) override;
         void raiseWarning(int level, int message, SyntaxNode terminal) override;
         void raiseWarning(int level, int message, SyntaxNode terminal, ustr_t arg) override;

         ObjectInfo defineObjectInfo(ref_t reference, ExpressionAttribute mode, bool checkMode);
         ObjectInfo definePredefined(ref_t reference/*, ExpressionAttribute mode*/);
         ObjectInfo defineConstant(SymbolInfo info);

         ref_t resolveImplicitIdentifier(ustr_t name, bool referenceOne, bool innnerMost);

         ref_t mapNewIdentifier(ustr_t identifier, Visibility visibility) override;

         ObjectInfo mapIdentifier(ustr_t identifier, bool referenceOne, ExpressionAttribute mode) override;
         ObjectInfo mapGlobal(ustr_t identifier, ExpressionAttribute mode) override;
         ObjectInfo mapWeakReference(ustr_t identifier, bool directResolved);
         ObjectInfo mapDictionary(ustr_t identifier, bool referenceOne, ExpressionAttribute mode) override;
         ObjectInfo mapType(SyntaxKey type, ustr_t identifier, TypeResolveMode mode) override;

         void defineIntConstant(ref_t reference, int value)
         {
            intConstants.add(reference, value);
         }

         NamespaceScope(ModuleScopeBase* moduleScope, ErrorProcessor* errorProcessor, CompilerLogic* compilerLogic, ExtensionMap* outerExtensionList) :
            Scope(nullptr),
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
            this->moduleScope = moduleScope;
            this->module = moduleScope->module;
            // by default - private visibility
            this->defaultVisibility = Visibility::Private;
            this->errorProcessor = errorProcessor;
            this->compilerLogic = compilerLogic;

            this->outerExtensionList = outerExtensionList;
         }
         NamespaceScope(NamespaceScope* parent);
      };

      struct FieldScope : Scope
      {
         ustr_t fieldName;

         Scope* getScope(ScopeLevel level) override
         {
            if (level == ScopeLevel::Field) {
               return this;
            }
            else return Scope::getScope(level);
         }

         FieldScope(Scope* parent, ustr_t fieldName);
      };

      struct SourceScope : Scope
      {
         Visibility visibility;
         ref_t      reference;
         bool       withDebugInfo;

         SourceScope(Scope* parent, ref_t reference, Visibility visibility, bool debugInfo);
      };

      struct TemplateScope : SourceScope
      {
         TemplateType type;
         bool         nestedMode;
         ustr_t       nestedPrefix;

         Scope* getScope(ScopeLevel level) override
         {
            if (level == ScopeLevel::Template) {
               return this;
            }
            else return Scope::getScope(level);
         }

         TemplateScope(Scope* parent, ref_t reference, Visibility visibility, bool TemplateScope);
      };

      struct SymbolScope : SourceScope
      {
         SymbolInfo   info;
         SymbolKind   type;

         pos_t        reserved1;             // defines managed frame size
         pos_t        reserved2;             // defines unmanaged frame size (excluded from GC frame chain)
         pos_t        reservedArgs;          // contains the maximal argument list

         Scope* getScope(ScopeLevel level) override
         {
            if (level == ScopeLevel::Symbol) {
               return this;
            }
            else return Scope::getScope(level);
         }

         int allocLocalAddress(int size)
         {
            int retVal = reserved2;

            reserved2 += align(size, moduleScope->localAlignment);

            return retVal;
         }

         void save();
         void load();

         static void saveSymbolInfo(ModuleBase* module, SymbolInfo& info, ref_t reference);

         SymbolScope(Scope* ns, ref_t reference, Visibility visibility, bool withDebugInfo);
      };

      struct ClassScope : SourceScope
      {
         ClassInfo   info;
         ref_t       extensionClassRef;
         bool        abstractMode;
         bool        abstractBasedMode;
         bool        extensionDispatcher;
         bool        withPrivateField;
         bool        withStaticConstructor;

         ForwardMap  nestedNamedClasses;

         Scope* getScope(ScopeLevel level) override
         {
            if (level == ScopeLevel::Class || level == ScopeLevel::OwnerClass) {
               return this;
            }
            else return Scope::getScope(level);
         }

         void addNestedNamedClass(ustr_t name, ref_t classRef)
         {
            assert(reference != 0);
            nestedNamedClasses.add(name, classRef);
         }

         void addMssgAttribute(mssg_t message, ClassAttribute attribute, mssg_t value)
         {
            ClassAttributeKey key = { message, attribute };
            info.attributes.exclude(key);
            info.attributes.add(key, value);
         }

         void addRefAttribute(mssg_t message, ClassAttribute attribute, ref_t value)
         {
            ClassAttributeKey key = { message, attribute };
            info.attributes.exclude(key);
            info.attributes.add(key, value);
         }

         void addAttribute(ClassAttribute attribute, ref_t value)
         {
            ClassAttributeKey key = { 0, attribute };
            info.attributes.exclude(key);
            info.attributes.add(key, value);
         }

         mssg_t getMssgAttribute(mssg_t message, ClassAttribute attribute)
         {
            return info.attributes.get({ message, attribute });
         }
         ref_t getAttribute(ClassAttribute attribute)
         {
            return info.attributes.get({ 0, attribute });
         }

         bool isClassClass() const
         {
            return test(info.header.flags, elClassClass);
         }

         bool isAbstract() const
         {
            return test(info.header.flags, elAbstract);
         }

         bool resolveAutoType(ObjectInfo& info, TypeInfo typeInfo, int size, int extra) override;

         ObjectInfo mapMember(ustr_t identifier) override;

         virtual ObjectInfo mapField(ustr_t identifier, ExpressionAttribute attr);
         ObjectInfo mapPrivateField(ustr_t identifier, ExpressionAttribute attr);

         ObjectInfo mapIdentifier(ustr_t identifier, bool referenceOne, ExpressionAttribute attr) override;

         ObjectInfo mapDictionary(ustr_t identifier, bool referenceOne, ExpressionAttribute mode) override;

         ObjectInfo mapType(SyntaxKey type, ustr_t identifier, TypeResolveMode mode) override;
         
         mssg_t retrieveByRefHandlerInvoker(mssg_t byRefMessageRef);

         void save();

         ClassScope(Scope* parent, ref_t reference, Visibility visibility, bool debugInfo);
      };

      class ClassClassScope : public ClassScope
      {
         // the reference to the proper class info (used for resolving class constants)
         ClassInfo* classInfo;
         ref_t      classInfoRef;

      public:
         Scope* getScope(ScopeLevel level) override
         {
            if (level == ScopeLevel::ClassClass) {
               return this;
            }
            else return ClassScope::getScope(level);
         }

         ref_t getProperClassRef() const { return classInfoRef; }

         ObjectInfo mapField(ustr_t identifier, ExpressionAttribute attr) override;
         ObjectInfo mapType(SyntaxKey type, ustr_t identifier, TypeResolveMode mode) override;

         ClassClassScope(Scope* parent, ref_t reference, Visibility visibility, ClassInfo* classInfo, ref_t classInfoRef, bool debugInfo);
      };

      struct MethodScope : Scope
      {
         mssg_t       message;
         LocalMap     parameters;

         int          selfLocal;
         int          messageLocalAddress;

         MethodInfo   info;
         pos_t        reserved1;             // defines managed frame size
         pos_t        reserved2;             // defines unmanaged frame size (excluded from GC frame chain)
         pos_t        reservedArgs;          // contains the maximal argument list

         bool         functionMode;
         bool         closureMode;
         bool         nestedMode;
         bool         targetSelfMode;
         bool         constructorMode;
         bool         isEmbeddable;
         bool         byRefReturnMode;
         bool         isExtension;

         Scope* getScope(ScopeLevel level) override
         {
            if (level == ScopeLevel::Method) {
               return this;
            }
            else return Scope::getScope(level);
         }

         mssg_t getAttribute(ClassAttribute attribute, bool ownerClass = true)
         {
            ClassScope* classScope = Scope::getScope<ClassScope>(*this, ownerClass ? ScopeLevel::OwnerClass : ScopeLevel::Class);

            return classScope->getMssgAttribute(message, attribute);
         }

         mssg_t getAttribute(mssg_t attrMessage, ClassAttribute attribute, bool ownerClass = true)
         {
            ClassScope* classScope = Scope::getScope<ClassScope>(*this, ownerClass ? ScopeLevel::OwnerClass : ScopeLevel::Class);

            return classScope->getMssgAttribute(attrMessage, attribute);
         }

         ObjectInfo mapIdentifier(ustr_t identifier, bool referenceOne, ExpressionAttribute attr) override;
         ObjectInfo mapParameter(ustr_t identifier, ExpressionAttribute attr);
         ObjectInfo mapSelf(bool memberMode = true, bool ownerClass = false);
         ObjectInfo mapSuper();
         ObjectInfo mapArgument(ustr_t identifier) override;

         void markAsAssigned(ObjectInfo object) override;

         bool isPrivate() const
         {
            return test(message, STATIC_MESSAGE);
         }

         bool isProtected() const
         {
            return test(info.hints, (ref_t)MethodHint::Protected);
         }

         static bool checkHint(MethodInfo& methodInfo, MethodHint hint)
         {
            return test(methodInfo.hints, (ref_t)hint);
         }
         static bool checkAnyHint(MethodInfo& methodInfo, MethodHint hint1, MethodHint hint2)
         {
            return testany(methodInfo.hints, (ref_t)hint1 | (ref_t)hint2);
         }
         bool checkHint(MethodHint hint) const
         {
            return test(info.hints, (ref_t)hint);
         }

         bool checkType(MethodHint type);

         bool isGeneric() const
         {
            return checkHint(MethodHint::Generic);
         }
         bool isYieldable() const
         {
            return checkHint(MethodHint::Yieldable);
         }
         bool isAsync() const
         {
            return checkHint(MethodHint::Async);
         }

         ref_t getClassRef(bool ownerClass = true)
         {
            ClassScope* scope = Scope::getScope<ClassScope>(*this, ownerClass ? ScopeLevel::OwnerClass : ScopeLevel::Class);

            return scope ? scope->reference : 0;
         }

         ref_t getClassFlags(bool ownerClass = true)
         {
            ClassScope* scope = Scope::getScope<ClassScope>(*this, ownerClass ? ScopeLevel::OwnerClass : ScopeLevel::Class);

            return scope ? scope->info.header.flags : 0;
         }

         Visibility getClassVisibility(bool ownerClass = true)
         {
            ClassScope* scope = Scope::getScope<ClassScope>(*this, ownerClass ? ScopeLevel::OwnerClass : ScopeLevel::Class);

            return scope ? scope->visibility : Visibility::Public;
         }

         bool resolveAutoOutput(TypeInfo typeInfo) override
         {
            if (info.outputRef == V_AUTO) {
               if (!typeInfo.typeRef)
                  typeInfo.typeRef = moduleScope->buildins.superReference;

               info.outputRef = typeInfo.typeRef;

               return true;
            }
            else return Scope::resolveAutoOutput(typeInfo);
         }

         bool checkFlowMode(CodeFlowMode) override
         {
            return false;
         }

         MethodScope(SourceScope* classScope);
      };

      typedef Map<int, SyntaxNode>        NodeMap;
      typedef CachedList<ObjectInfo, 3>   VerifiedMap;

      struct BranchVerification
      {
         bool        inverted = false;
         VerifiedMap notTrueOnes;
         VerifiedMap trueOnes;

         VerifiedMap* forTrueBranch()
         {
            return inverted ? &notTrueOnes : &trueOnes;
         }

         VerifiedMap* forFalseBranch()
         {
            return inverted ? &trueOnes : &notTrueOnes;
         }
      };

      struct CodeScope : Scope
      {
         // scope local variables
         LocalMap       locals;
         NodeMap        localNodes;
         ShortcutMap    shortcuts;

         VerifiedMap    verifiedObjects;

         pos_t          allocated1, reserved1;       // defines managed frame size
         pos_t          allocated2, reserved2;       // defines unmanaged frame size

         bool           withRetStatement;

         CodeFlowMode   flowMode;

         Scope* getScope(ScopeLevel level) override
         {
            if (level == ScopeLevel::Code) {
               return this;
            }
            else return Scope::getScope(level);
         }

         ref_t getClassFlags(bool ownerClass = true)
         {
            ClassScope* scope = Scope::getScope<ClassScope>(*this, ownerClass ? ScopeLevel::OwnerClass : ScopeLevel::Class);

            return scope ? scope->info.header.flags : 0;
         }

         mssg_t getMessageID()
         {
            MethodScope* scope = Scope::getScope<MethodScope>(*this, ScopeLevel::Method);

            return scope ? scope->message : 0;
         }
         bool isSealedMethod()
         {
            MethodScope* scope = Scope::getScope<MethodScope>(*this, ScopeLevel::Method);

            return scope->checkType(MethodHint::Sealed);
         }

         TypeInfo getOutputInfo()
         {
            MethodScope* scope = Scope::getScope<MethodScope>(*this, ScopeLevel::Method);
            if (scope) {
               return { scope->info.outputRef, 0, scope->checkHint(MethodHint::Nillable) };
            }
            return {};
         }

         bool isByRefHandler()
         {
            MethodScope* scope = Scope::getScope<MethodScope>(*this, ScopeLevel::Method);

            return scope ? scope->byRefReturnMode : false;
         }

         bool isExtension()
         {
            MethodScope* scope = Scope::getScope<MethodScope>(*this, ScopeLevel::Method);

            return scope ? scope->isExtension : false;
         }

         bool isNillableOutput()
         {
            MethodScope* scope = Scope::getScope<MethodScope>(*this, ScopeLevel::Method);

            return scope ? (scope->checkHint(MethodHint::Nillable) || scope->info.outputRef == 0) : false;
         }

         bool resolveAutoType(ObjectInfo& info, TypeInfo typeInfo, int size, int extra) override;

         void markAsAssigned(ObjectInfo object) override;

         ObjectInfo mapIdentifier(ustr_t identifier, bool referenceOne, ExpressionAttribute attr) override;

         ObjectInfo mapByRefReturnArg();

         int newLocal()
         {
            allocated1++;
            if (allocated1 > reserved1)
               reserved1 = allocated1;

            return allocated1;
         }
         int allocLocalAddress(int size)
         {
            int retVal = allocated2;

            allocated2 += align(size, moduleScope->localAlignment);
            if (allocated2 > reserved2)
               reserved2 = allocated2;

            return retVal;
         }

         ObjectInfo mapLocal(ustr_t identifier);

         void mapNewLocal(ustr_t local, int level)
         {
            locals.add(local, Parameter(level));
         }
         void mapNewLocal(ustr_t local, int level, TypeInfo typeInfo)
         {
            locals.add(local, Parameter(level, typeInfo));
         }
         void mapNewLocal(ustr_t local, int level, TypeInfo typeInfo, int size)
         {
            locals.add(local, Parameter(level, typeInfo, size));
         }
         void mapNewLocal(ustr_t local, int level, TypeInfo typeInfo, int size, bool unassigned)
         {
            locals.add(local, Parameter(level, typeInfo, size, unassigned));
         }

         ObjectInfo newShortcut(ustr_t identifier) override
         {
            // return unknown result if there are locals / shortcuts with the same name in the same scope
            if (shortcuts.exist(identifier) || locals.exist(identifier))
               return {};

            pos_t index = shortcuts.count();

            shortcuts.add(identifier, {});

            return { ObjectKind::Shortcut, index };
         }

         void mapShortcut(int index, ObjectInfo info) const
         {
            assert(index >= 0);

            for (auto it = shortcuts.start(); !it.eof(); ++it) {
               if (!index) {
                  (*it) = info;

                  break;
               }
               index--;
            }

            assert(index == 0);
         }

         bool checkFlowMode(CodeFlowMode mode) override
         {
            if (flowMode == mode) {
               return true;
            }
            else return Scope::checkFlowMode(mode);
         }

         void syncStack(MethodScope* methodScope) const;
         void syncStack(CodeScope* parentScope);
         void syncStack(SymbolScope* methodScope) const;

         CodeScope(SymbolScope* scope);
         CodeScope(MethodScope* scope);
         CodeScope(CodeScope* scope);
      };

      struct MetaScope : Scope
      {
         ScopeLevel scopeLevel;

         Scope* getScope(ScopeLevel level) override
         {
            if (level == ScopeLevel::Meta) {
               return this;
            }
            else return Scope::getScope(level);
         }

         static ObjectInfo mapProject();
         static ObjectInfo mapProjectContants();

         ObjectInfo mapDecl();
         ObjectInfo mapIdentifier(ustr_t identifier, bool referenceOne, ExpressionAttribute attr) override;
         ObjectInfo mapMember(ustr_t identifier) override;

         MetaScope(Scope* parent, ScopeLevel scopeLevel);
      };

      struct ExprScope : Scope
      {
         bool              trackingClosureLocals;
         bool              unboxingConflictFound;
         ObjectKeyMap      tempLocals;
         ObjectTrackingMap trackingLocals;  // is used to keep track of used in the closure local variables (when trackingClosureLocals is on)

         pos_t allocatedArgs;
         pos_t tempAllocated1;
         pos_t tempAllocated2;

         Scope* getScope(ScopeLevel level) override
         {
            if (level == ScopeLevel::Expr) {
               return this;
            }
            else return Scope::getScope(level);
         }

         ref_t getClassRef(bool ownerClass = true)
         {
            ClassScope* scope = Scope::getScope<ClassScope>(*this, ownerClass ? ScopeLevel::OwnerClass : ScopeLevel::Class);

            return scope ? scope->reference : 0;
         }
         ref_t getClassFlags(bool ownerClass = true)
         {
            ClassScope* scope = Scope::getScope<ClassScope>(*this, ownerClass ? ScopeLevel::OwnerClass : ScopeLevel::Class);

            return scope ? scope->info.header.flags : 0;
         }
         ref_t isSealed(bool ownerClass = true)
         {
            ClassScope* scope = Scope::getScope<ClassScope>(*this, ownerClass ? ScopeLevel::OwnerClass : ScopeLevel::Class);

            return scope ? test(scope->info.header.flags, elSealed) : false;
         }
         ref_t isExtension(bool ownerClass = true)
         {
            ClassScope* scope = Scope::getScope<ClassScope>(*this, ownerClass ? ScopeLevel::OwnerClass : ScopeLevel::Class);

            return scope ? (scope->extensionClassRef != 0) : false;
         }

         ObjectInfo mapSelf(bool ownerClass = false)
         {
            MethodScope* scope = Scope::getScope<MethodScope>(*this, ScopeLevel::Method);
            if (scope) {
               return scope->mapSelf(!scope->isExtension, ownerClass);
            }
            else return {};
         }

         ObjectInfo mapIdentifier(ustr_t identifier, bool referenceOne, ExpressionAttribute attr) override;
         ObjectInfo mapMember(ustr_t identifier) override;
         ObjectInfo mapGlobal(ustr_t globalReference, ExpressionAttribute mode = ExpressionAttribute::None) override;

         void markAsAssigned(ObjectInfo object) override
         {
            parent->markAsAssigned(object);
         }

         int newTempLocal();

         void reserveArgs(pos_t argsCount)
         {
            allocatedArgs = _max(allocatedArgs, argsCount);
         }

         void syncStack();
         void commitTempStack(int& prevAllocated1, int& prevAllocated2);
         void freeTempStack(int prevAllocated1, int prevAllocated2);

         ExprScope(SourceScope* parent);
         ExprScope(CodeScope* parent);
      };

      struct InlineScope : Scope
      {
         NamespaceScope* ns;
         ShortcutMap     arguments;

         ObjectInfo mapMember(ustr_t identifier) override;
         ObjectInfo mapIdentifier(ustr_t identifier, bool referenceOne, ExpressionAttribute attr) override;

         InlineScope(Scope* parent, NamespaceScope* ns)
            : Scope(parent), ns(ns), arguments({})
         {
         }
      };

      struct InlineClassScope : ClassScope
      {
         struct Outer
         {
            ref_t       reference;
            bool        updated;
            ObjectInfo  outerObject;

            Outer()
               : reference(INVALID_REF), updated(false), outerObject({})
            {
            }
         };

         Map<ustr_t, Outer, allocUStr, freeUStr> outers;

         ref_t expectedRef;

         virtual Outer mapParent();
         virtual Outer mapOwner();
         virtual Outer mapSelf();

         ObjectInfo mapMember(ustr_t identifier) override;

         Scope* getScope(ScopeLevel level) override
         {
            if (level == ScopeLevel::Class) {
               return this;
            }
            else return Scope::getScope(level);
         }

         ObjectInfo mapIdentifier(ustr_t identifier, bool referenceOne, ExpressionAttribute attr) override;

         bool markAsPresaved(ObjectInfo object);

         bool checkFlowMode(CodeFlowMode) override
         {
            return false;
         }

         InlineClassScope(ExprScope* owner, ref_t reference, bool debugInfo);
      };

      struct StatemachineClassScope : InlineClassScope
      {
         typedef Map<int, int> LocalFieldMapping;

         pos_t contextSize;
         ref_t typeRef;
         ref_t resultRef;
         bool  asyncMode;

         LocalFieldMapping localMappings;

         ObjectInfo mapContextField()
         {
            return { ObjectKind::Field };
         }
         ObjectInfo mapCurrentField();

         Scope* getScope(ScopeLevel level) override
         {
            if (level == ScopeLevel::Statemachine) {
               return this;
            }
            else return InlineClassScope::getScope(level);
         }

         Outer mapParent() override
         {
            return mapSelf();
         }

         Outer mapOwner() override
         {
            return mapSelf();
         }

         StatemachineClassScope(ExprScope* owner, ref_t reference, bool asyncMode, bool withDebugInfo);
      };

      struct TerminalAttributes
      {
         bool variableMode;
         bool forwardMode;
         bool refOp;
         bool outRefOp;
         bool mssgOp;
         bool memberMode;
         bool argMode;

         bool isAnySet() const
         {
            return forwardMode || variableMode || refOp || outRefOp || mssgOp || memberMode || argMode;
         }
      };

      class CommonHelper
      {
      protected:
         Compiler* compiler;

      public:
         CommonHelper(Compiler* compiler)
            : compiler(compiler)
         {

         }
      };

      class Namespace : public CommonHelper
      {
         friend class Compiler;

         void declareNamespace(SyntaxNode node, bool ignoreImport = false, bool ignoreExtensions = false);
         void declareMemberIdentifiers(SyntaxNode node);
         bool declareMembers(SyntaxNode node, bool& repeatMode, bool forced);

      public:
         NamespaceScope scope;

         void declare(SyntaxNode node, bool withMembers);

         Namespace(Compiler* compiler, ModuleScopeBase* moduleScope, ErrorProcessor* errorProcessor, CompilerLogic* compilerLogic,
            ExtensionMap* outerExtensionList);
         Namespace(Compiler* compiler, NamespaceScope* parent);
      };

      class MetaExpression : public CommonHelper
      {
         friend class Compiler;

         Interpreter*   interpreter;
         Scope*         scope;

         void generateObject(SyntaxTreeWriter& writer, SyntaxNode node, bool& failed);
         void generateNameOperation(SyntaxTreeWriter& writer, SyntaxNode node, bool& failed);
         void generateExpression(SyntaxTreeWriter& writer, SyntaxNode node, bool& failed);
         void generateMethod(SyntaxTreeWriter& writer, SyntaxNode node, bool& failed);

      public:
         ObjectInfo generateNestedConstant(SyntaxNode node, bool stopOnError, ref_t constRef);

         MetaExpression(Compiler* compiler, Scope* scope, Interpreter* interpreter);
      };

      class Symbol : public CommonHelper
      {
         friend class Compiler;

      public:
         SymbolScope scope;

         bool isDeclared()
         {
            return scope.moduleScope->isSymbolDeclared(scope.reference);
         }

         Symbol(Namespace& ns, ref_t reference, Visibility visibility);
         Symbol(Compiler* compiler, NamespaceScope* parent, ref_t reference, Visibility visibility);
      };

      class Class : public CommonHelper
      {
         friend class Compiler;

         ClassScope        scope;
         bool              nestedMode;

         void resolveClassPostfixes(SyntaxNode node, bool extensionMode);

         void declareClassClass(ClassScope& classClassScope, SyntaxNode node, ref_t parentRef);

         void validateClassParent(SyntaxNode node);

      public:
         bool isParentDeclared(SyntaxNode node);

         bool isDeclared()
         {
            return scope.moduleScope->isDeclared(scope.reference);
         }

         void declare(SyntaxNode node);

         void compile(BuildTreeWriter& writer, NamespaceScope& ns, SyntaxNode node);

         void load();

         Class(Compiler* compiler, Scope* parent, ref_t reference, Visibility visibility, bool debugInfo);
         Class(Namespace& ns, ref_t reference, Visibility visibility, bool debugInfo);
      };

      class ClassClass : public CommonHelper
      {
         friend class Compiler;

         ClassClassScope   scope;

      public:
         void load();

         ClassClass(Class& classHelper);
      };

      class Method : public CommonHelper
      {
         friend class Compiler;

         MethodScope scope;

         bool isMethodInvoker(SyntaxNode current);

         void compileConstructor(BuildTreeWriter& writer, SyntaxNode current, ClassScope& classClassScope);

      public:
         void compile(BuildTreeWriter& writer, SyntaxNode current);
         void compileConstructor(BuildTreeWriter& writer, SyntaxNode current, ClassClass& classClassHelper);

         Method(Class& cls);
         Method(Compiler* compiler, ClassScope& classScope);
      };

      class Code : public CommonHelper
      {
         friend class Compiler;

         CodeScope scope;

      public:
         Code(Method& method);
      };

      class Expression : public MessagingOperator, public CommonHelper
      {
         friend class Compiler;

         ExprScope            scope;
         BuildTreeWriter*     writer;

         BranchVerification*  branchVerification;

         ArgumentsInfo*       updatedOuterArgs;

         bool                 withDebugInfo;

         bool isDirectMethodCall(SyntaxNode& node, bool isProperty);
         bool isLocalVariable(SyntaxNode node);

         bool resolveAndValidate(ObjectInfo target, ref_t targetRef, mssg_t message,
            CheckMethodResult& result, bool weakCall, bool allowPrivateCall);

         bool checkValidity(ObjectInfo target, CheckMethodResult& result, bool allowPrivateCall);
         bool checkValidity(ObjectInfo target, MessageResolution& resolution, bool allowPrivateCall);

         void resolveSpeadOperationArgAtCompiletime(SyntaxNode node, ObjectInfo source);

         void prepareConflictResolution();

         void unboxAutoRangeCollection(SyntaxNode& spreadNode, SyntaxNode& tupleNode, ObjectInfo source,
            ref_t actionRef, bool functionMode);

         ObjectInfo compileLookAhead(SyntaxNode node, TypeInfo targetType, ExpressionAttribute attrs);

         ObjectInfo compileNewOperation(SyntaxNode node, TypeInfo targetType);
         ObjectInfo compileNewArrayOperation(SyntaxNode node, TypeInfo targetType, ExpressionAttribute mode);
         ObjectInfo compileMessageOperation(SyntaxNode node, TypeInfo targetType, ExpressionAttribute attrs);
         ObjectInfo compilePropertyOperation(SyntaxNode node, TypeInfo targetType, ExpressionAttribute attrs);
         ObjectInfo compileNillableMessageOperation(SyntaxNode node, TypeInfo expectedType, ExpressionAttribute attrs);
         ObjectInfo compileNotNilMessageOperation(SyntaxNode node, TypeInfo expectedType, ExpressionAttribute attrs);
         ObjectInfo compileAltMessageOperation(SyntaxNode node/*, ref_t expectedRef, ExpressionAttribute attrs*/);

         ObjectInfo compileOperation(SyntaxNode node, int operatorId, TypeInfo expectedType, ExpressionAttribute mode);
         ObjectInfo compileValueOperation(SyntaxNode node, int operatorId, TypeInfo targetType, ExpressionAttribute mode);
         ObjectInfo compileSetValueOperation(SyntaxNode lnode, SyntaxNode rnode, int operatorId);
         ObjectInfo compileEvalOnlySpecialOperation(SyntaxNode node);
         ObjectInfo compileIsOperation(SyntaxNode node);
         ObjectInfo compileSpecialOperation(/*SyntaxNode node, */int operatorId/*, ref_t expectedRef*/);
         ObjectInfo compileAssignOperation(SyntaxNode node, int operatorId, ref_t expectedRef);
         ObjectInfo compileIndexAssignOperation(SyntaxNode lnode, SyntaxNode rnode, int operatorId, ref_t expectedRef);
         ObjectInfo compileBoolOperation(SyntaxNode node, int operatorId);
         ObjectInfo compileIndexerOperation(SyntaxNode node, int operatorId, ref_t expectedRef);
         ObjectInfo compileBranchingOperation(SyntaxNode node, int operatorId, bool retValExpected, bool withoutDebugInfo);
         ObjectInfo compileCatchOperation(SyntaxNode node);
         ObjectInfo compileFinalOperation(SyntaxNode node, ExpressionAttribute mode);
         ObjectInfo compileAltOperation(SyntaxNode node);
         ObjectInfo compileIsNilOperation(SyntaxNode node);
         ObjectInfo compileTupleAssigning(SyntaxNode node);
         ObjectInfo compileSwitchOperation(SyntaxNode node, ref_t expectedRef, bool retValExpected, bool withoutDebugInfo);

         ObjectInfo compileAssigning(SyntaxNode loperand, SyntaxNode roperand, ExpressionAttribute mode);

         ObjectInfo compileMessageOperationR(ObjectInfo target, SyntaxNode node, bool propertyMode);
         ObjectInfo compileMessageOperationR(SyntaxNode node, SyntaxNode messageNode, ObjectInfo source, ArgumentsInfo& arguments,
            TypeInfo expectedType, bool propertyMode, bool probeMode, bool ignoreVariadics, ExpressionAttribute attrs);

         ObjectInfo compileLoop(SyntaxNode node, ExpressionAttribute mode);
         ObjectInfo compileExtern(SyntaxNode node, ExpressionAttribute mode);

         ObjectInfo compileNested(InlineClassScope& classCcope, ExpressionAttribute mode);

         ObjectInfo compileNested(SyntaxNode node, ExpressionAttribute mode);
         ObjectInfo compileClosure(SyntaxNode node, ref_t targetRef, ExpressionAttribute mode);
         ObjectInfo compileWeakOperation(SyntaxNode node, ref_t* arguments, pos_t argLen,
            ObjectInfo& loperand, ArgumentsInfo& messageArguments, mssg_t message, TypeInfo expectedType);

         ObjectInfo compileNewOp(SyntaxNode node, ObjectInfo source, ref_t signRef, ArgumentsInfo& arguments);

         ObjectInfo typecastObject(SyntaxNode node, ObjectInfo source, ref_t targetRef, bool nillable);

         ObjectInfo validateObject(SyntaxNode node, ObjectInfo retVal,
            ref_t targetRef, bool noPrimitives, bool paramMode, bool dynamicRequired, bool nillable);

         ObjectInfo compileExternalOp(SyntaxNode node, ObjectInfo& source, ArgumentsInfo& arguments, TypeInfo expectedType);

         ObjectInfo compileNewArrayOp(SyntaxNode node, TypeInfo typeInfo, ref_t targetRef, ArgumentsInfo& arguments);

         ObjectInfo convertObject(SyntaxNode node, ObjectInfo source, ref_t targetRef, bool dynamicRequired,
            bool withoutBoxing, bool nillable, bool directConversion);

         void handleNillableMessageCall(SyntaxNode node, mssg_t message, ObjectInfo target);
         void handleNillableReturn(SyntaxNode node, ObjectInfo target);
         void handleNillableAssign(SyntaxNode node, ObjectInfo target);

         ObjectInfo compileByRefHandlerCall(ObjectInfo target, ref_t targetRef, mssg_t handler, MethodScope& methodScope);

         ObjectInfo compileOperation(SyntaxNode loperand, SyntaxNode roperand,
            int operatorId, TypeInfo expectedType);
         ObjectInfo compileOperation(SyntaxNode node, ArgumentsInfo& messageArguments,
            int operatorId, TypeInfo expectedType);

         ObjectInfo compileBranchingOperation(SyntaxNode node, ObjectInfo loperand, SyntaxNode rnode,
            SyntaxNode r2node, int operatorId, bool retValExpected, bool withoutDebugInfo);

         bool setSignatureElement(ObjectInfo argInfo, ref_t* signatures, size_t& signatureLen,
            ArgumentListType& argListType, bool lastVArg, bool isNillable);
         ref_t compileMessageArguments(SyntaxNode current, ArgumentsInfo& arguments, ref_t expectedSignRef, ExpressionAttribute mode,
            ArgumentListType& argListType, int nillableArgs);

         ObjectInfo declareTempLocal(ref_t typeRef, bool dynamicOnly = true);
         ObjectInfo declareTempStructure(SizeInfo sizeInfo);

         ObjectInfo boxArgument(ObjectInfo info, bool stackSafe, bool boxInPlace, bool allowingRefArg, ref_t targetRef = 0);
         ObjectInfo boxArgumentLocally(ObjectInfo info, bool stackSafe, bool forced);
         ObjectInfo boxLocally(ObjectInfo info, bool stackSafe, bool noLocalUnboxing);
         ObjectInfo boxPtrLocally(ObjectInfo info);
         ObjectInfo boxArgumentInPlace(ObjectInfo info, ref_t targetRef = 0);
         ObjectInfo boxRefArgumentLocallyInPlace(ObjectInfo info, ref_t targetRef = 0);
         ObjectInfo boxRefArgumentInPlace(ObjectInfo info, ref_t targetRef = 0);
         ObjectInfo boxVariadicArgument(ObjectInfo info);
         ObjectInfo boxEncapseField(ObjectInfo info, bool stackSafe);

         ObjectInfo unboxArguments(ObjectInfo retVal, bool clearInfo);

         void unboxRetVal(ObjectInfo retVal);
         void unboxArgument(ObjectKey key, ObjectInfo temp);
         void unboxArgumentLocaly(ObjectInfo tempLocal, ObjectKey targetKey);
         void unboxOuterArgs();

         ObjectInfo saveToTempLocal(ObjectInfo object);
         ObjectInfo saveAddressToTemplocal(ObjectInfo object);

         ObjectInfo compileBranchingOperands(SyntaxNode rnode, SyntaxNode r2node, bool retValExpected, bool withoutDebugInfo);
         ObjectInfo compileTernaryOperands(SyntaxNode rnode, SyntaxNode r2node, BuildNode& opNode, bool withoutDebugInfo);

         ObjectInfo compileNativeConversion(SyntaxNode node, ObjectInfo source, ref_t operationKey);

         ObjectInfo allocateResult(ref_t resultRef);

         void compileNestedInitializing(InlineClassScope& classScope, ref_t nestedRef, int& preservedContext);

         void compileYieldOperation(SyntaxNode node);
         ObjectInfo compileAsyncOperation(SyntaxNode node, ref_t targetRef, bool valueExpected, bool dynamicRequired, bool retMode);

         bool compileAssigningOp(ObjectInfo target, ObjectInfo source, bool& nillableOp);

         ref_t mapNested(ExpressionAttribute mode);

         bool resolveAutoType(ObjectInfo source, ObjectInfo& target);

         void writeMessageArguments(ObjectInfo& target, mssg_t message, ArgumentsInfo& arguments, ObjectInfo& lenLocal,
            int& stackSafeAttr, bool targetOverridden, bool found, ArgumentListType argType, bool stackSafe);

         void convertIntLiteralForOperation(SyntaxNode node, int operatorId, ArgumentsInfo& messageArguments);

         bool isUnboxingRequiredForTempLocal(ObjectInfo tempLocal);

         ObjectInfo defineEncapseField(ObjectInfo& loperand, TypeInfo outputInfo, int fieldOffset);

         void loadMessagingScope(ObjectInfo source, bool ignoreVariadics, MessagingScope& callScope);

      public:
         ref_t mapExtension(ref_t targetRef, MessageCallContext& context, mssg_t& message, int& resolvedStackSafeAttr) override;
         bool getScopeClassInfo(ref_t& flags, ref_t& classRef) override
         {
            classRef = scope.getClassFlags();
            flags = scope.getClassRef();

            return true;
         }

         bool validateShortCircle(mssg_t message, ObjectInfo target);

         ref_t resolveStrongType(TypeInfo typeInfo, bool declarationMode) override;

         void resolvedExtensionTemplate(ObjectInfo source, MessageCallContext& messageContext);

         void handleUnsupportedMessageCall(SyntaxNode node, mssg_t message, ref_t targetRef, bool weakTarget, bool strongResolved);
         void handleNillableArguments(SyntaxNode node, ArgumentsInfo& arguments, int nillableArgs);

         void showContextInfo(mssg_t message, ref_t targetRef, int infoMessage);

         bool writeObjectInfo(ObjectInfo info, bool allowMeta = false);
         void writeObjectInfo(ObjectInfo info, SyntaxNode node)
         {
            if (!writeObjectInfo(info))
               scope.raiseError(errInvalidOperation, node);
         }

         void compileAssigning(SyntaxNode node, ObjectInfo target, ObjectInfo source, bool noConversion = false);
         void compileConverting(SyntaxNode node, ObjectInfo source, ref_t targetRef, bool stackSafe);

         void compileCallOperation(SyntaxNode node, ObjectInfo target, ref_t targetRef,
            BuildKey operation, mssg_t operationArg, bool indexedCallMode, bool targetOverridden);

         void freeVArgList(ObjectInfo lenLocal);
         void calculateMessage(ObjectInfo lenLocal, mssg_t message);

         ObjectInfo compileSymbolRoot(SyntaxNode bodyNode, ExpressionAttribute mode, ref_t targetRef);
         ObjectInfo compileRoot(SyntaxNode node, ExpressionAttribute mode);
         ObjectInfo compileReturning(SyntaxNode node, ExpressionAttribute mode, TypeInfo outputInfo);
         ObjectInfo handleReturning(SyntaxNode node, ObjectInfo retVal, ExpressionAttribute mode, bool byRefHandler,
            bool nillableOutput, TypeInfo outputInfo);

         ObjectInfo compile(SyntaxNode node, TypeInfo targetType, ExpressionAttribute mode);
         ObjectInfo compileObject(SyntaxNode node, ExpressionAttribute mode);
         ObjectInfo compileCollection(SyntaxNode node, ExpressionAttribute mode, ref_t targetRef);
         ObjectInfo compileCollection(SyntaxNode node, SyntaxNode current, ref_t collectionTypeRef, bool constOne);
         ObjectInfo compileTupleCollection(SyntaxNode node, ref_t targetRef);
         ObjectInfo compileKeyValue(SyntaxNode node/*, ExpressionAttribute mode*/);
         ObjectInfo compileClosureOperation(SyntaxNode node, ref_t targetRef);
         ObjectInfo compileAddressOperation(SyntaxNode node, ref_t targetRef);
         ObjectInfo compileInterpolation(SyntaxNode node);
         ObjectInfo compileInlineOperation(ref_t inlineTreeRef, ArgumentsInfo& arguments, ref_t outputRef);
         ObjectInfo compileRuntimeSpreadOperation(SyntaxNode current);

         ObjectInfo compileSubCode(SyntaxNode node, ExpressionAttribute mode, bool withoutNewScope = false, VerifiedMap* verified = nullptr);

         Expression(Symbol& symbol, BuildTreeWriter& writer);
         Expression(Code& code, BuildTreeWriter& writer, bool debugInfo);
         Expression(Compiler* compiler, CodeScope& codeScope, BuildTreeWriter& writer, bool debugInfo, ArgumentsInfo* updatedOuterArgs/* = nullptr*/);
         Expression(Compiler* compiler, SourceScope& symbolScope, BuildTreeWriter& writer);
      };

      class MessageCallOp
      {
         friend class      Compiler;

         ref_t             templateArgs[ARG_COUNT];
         Expression*       expr;
         ModuleScopeBase*  moduleScope;
         ObjectInfo        target;
         MessagingScope    callScope;
         bool              asyncOp;

         SyntaxNode        node;

         void compileCall(bool found, BuildKey operation, MessageResolution& resolution,
            int stackSafe, ArgumentsInfo& arguments, bool indexedCallMode, bool targetOverridden, ExpressionAttributes mode);

      public:
         mssg_t getOpMessageId()
         {
            return callScope.context.weakMessage;
         }
         ref_t getImplicitSignatureRef()
         {
            return callScope.context.implicitSignatureRef;
         }

         bool isFunctionMessage()
         {
            return test(callScope.context.weakMessage, FUNCTION_MESSAGE);
         }
         bool isFunctionCall(pos_t argCount);

         mssg_t resolveMessageAtCompileTime(ref_t& expectedSignRef, int& resolvedNillableArgs, ExpressionAttribute& paramMode);
         MessageResolution resolveByRefHandler(TypeInfo expectedType);

         BuildKey defineCallOperation(CheckMethodResult& result, ObjectInfo& retVal,
            bool withVArgParam, bool checkShortCircle, bool& indexedCallMode);

         void initOp(mssg_t message, ExpressionAttribute attrs);
         void initOp(mssg_t message, ExpressionAttribute attrs, ref_t implicitSignatureRef);
         void overrideOp(mssg_t message, ObjectInfo target);
         void overrideOp(mssg_t message);
         void overrideTarget(ObjectInfo target);
         void markAsVariadic()
         {
            callScope.context.weakMessage |= VARIADIC_MESSAGE;
         }
         void markAsWeak()
         {
            callScope.weakOp = true;
         }
         void initTemplateArgs(SyntaxNode& argNode);

         void setImplicitSignature(ref_t implicitSignatureRef)
         {
            callScope.context.implicitSignatureRef = implicitSignatureRef;
         }

         ObjectInfo compile(MessageResolution resolution, ArgumentsInfo& arguments, ExpressionAttributes mode);

         MessageCallOp(Expression* expr, SyntaxNode node, ObjectInfo source, bool ignoreVariadics, bool asyncOp);
      };

      class NestedClass : public CommonHelper
      {
         friend class Compiler;

      protected:
         BuildTreeWriter* writer;

      public:
         InlineClassScope scope;

         NestedClass(Compiler* compiler, Expression& code, ref_t nestedRef, BuildTreeWriter& writer);
      };

      class LambdaClosure : public NestedClass
      {
         friend class Compiler;

         ref_t resolveClosure(mssg_t closureMessage, ref_t outputRef);
         ref_t declareClosureParameters(MethodScope& methodScope, SyntaxNode argNode, bool& weakMessage);

         void includeMethod(MethodScope& methodScope);

      public:
         void declareClosureMessage(MethodScope& methodScope, SyntaxNode node);
         void compileExpressionMethod(MethodScope& scope, SyntaxNode node);
         void compileClosureMethod(MethodScope& scope, SyntaxNode node);
         void compileClosureByRefHandler(MethodScope& invokerScope, mssg_t byRefHandler, SyntaxNode node);

         void compile(SyntaxNode node);

         LambdaClosure(Compiler* compiler, Expression& code, ref_t nestedRef, BuildTreeWriter& writer, ref_t parentRef);
      };

      class Preparator : public CommonHelper
      {
         friend class Compiler;

         ModuleScopeBase*     moduleScope;
         ForwardResolverBase* forwardResolver;

         ustr_t resolveForward(ustr_t forward);

         ref_t safeMapReference(ustr_t forward);
         ref_t mapReference(ustr_t forward);
         ref_t safeMapWeakReference(ustr_t forward);

      public:
         void mapBuildinReferences();
         void mapBuildinMessages();
         void mapBuildinVariable();

         Preparator(Compiler* compiler, ModuleScopeBase* moduleScope, ForwardResolverBase* forwardResolver)
            : CommonHelper(compiler), moduleScope(moduleScope), forwardResolver(forwardResolver)
         {
         }
      };

      friend class CommonHelper;
      friend class Namespace;
      friend class Class;
      friend class Method;
      friend class Symbol;
      friend class Expression;

   private:
      CompilerLogic*         _logic;
      TemplateProssesorBase* _templateProcessor;
      ErrorProcessor*        _errorProcessor;
      PresenterBase*         _presenter;

      bool                   _optMode;
      bool                   _lookaheadOptMode;
      bool                   _tapeOptMode;
      bool                   _withMethodParamInfo;
      bool                   _trackingUnassigned;
      bool                   _withConditionalBoxing;
      bool                   _evaluateOp;
      bool                   _verbose;
      bool                   _noValidation;
      bool                   _withDebugInfo;
      bool                   _strictTypeEnforcing;
      bool                   _nullableTypeWarning;
      bool                   _checkHiddenDeclaration;
      bool                   _strictMapping;

      void printErrorWithClassInfo(Scope& scope, SyntaxNode node, ref_t targerRef, ref_t sourceRef, int error);

      mssg_t overwriteAsAsyncFunction(Scope& scope, mssg_t weakMessage);

      void addTypeInfo(Scope& scope, SyntaxNode node, SyntaxKey key, TypeInfo typeInfo);

      void importExtensions(NamespaceScope& ns, ustr_t importedNs);
      void loadExtensions(NamespaceScope& ns, bool internalOne);

      void saveFrameAttributes(BuildTreeWriter& writer, Scope& scope, pos_t reserved, pos_t reservedN);

      ref_t resolveYieldType(Scope& scope, SyntaxNode node);
      ref_t declareAsyncStatemachine(StatemachineClassScope& scope, SyntaxNode node);

      pos_t saveMetaInfo(ModuleBase* module, ustr_t value, ustr_t postfix);

      ref_t mapNewTerminal(Scope& scope, ustr_t prefix, SyntaxNode nameNode, ustr_t postfix, Visibility visibility, bool ignoreDuplicates = false);
      mssg_t mapMethodName(MethodScope& scope, pos_t paramCount, ustr_t actionName, ref_t actionRef,
         ref_t flags, ref_t* signature, size_t signatureLen, bool withoutWeakMessages, bool noSignature);
      mssg_t mapMessage(Scope& scope, SyntaxNode node, bool propertyMode, bool extensionMode, bool probeMode);

      ExternalInfo mapExternal(Scope& scope, SyntaxNode node, ObjectInfo& source);
      ExternalInfo mapExternalVariable(Scope& scope, SyntaxNode node, ref_t nameRef);
      static ObjectInfo mapClassSymbol(Scope& scope, ref_t classRef);
      ObjectInfo mapConstructorTarget(MethodScope& scope);

      ref_t mapConstantReference(Scope& scope);

      ref_t mapTemplateType(Scope& scope, SyntaxNode terminal, pos_t parameterCount);

      ref_t mapExtension(BuildTreeWriter& writer, Scope& scope, MessageCallContext& context,
         ref_t objectRef, mssg_t& resolvedMessage, int& stackSafeAttr, bool withDebugInfo, bool singleDispatchMode = false);

      mssg_t defineMultimethod(Scope& scope, mssg_t messageRef, bool extensionMode);

      bool evalCondStatement(Scope& scope, SyntaxNode& node);
      void skipCondStatement(SyntaxNode& node);

      void declareShortcut(NamespaceScope& scope, SyntaxNode node);

      void declareTemplateAttributes(Scope& scope, SyntaxNode node, TemplateTypeList& parameters,
         TypeAttributes& attributes, bool declarationMode, bool objectMode);
      void declareIncludeAttributes(Scope& scope, SyntaxNode node, bool& textBlock);

      bool checkifSingleObject(Scope& scope, SyntaxNode node);

      ref_t saveInlineExpression(MethodScope& scope, SyntaxNode node);

      static int defineFieldSize(Scope& scope, ObjectInfo info);

      static ObjectInfo defineEncapseSource(ObjectInfo info);

      ObjectInfo defineArrayType(Scope& scope, ObjectInfo info, bool declarationMode, bool readOnly);
      ref_t defineArrayType(Scope& scope, ref_t elementRef, bool declarationMode);

      ref_t resolveStrongType(Scope& scope, TypeInfo typeInfo, bool declarationMode = false);
      TypeInfo resolveStrongTypeInfo(Scope& scope, TypeInfo typeInfo, bool declarationMode = false);

      ref_t retrieveType(Scope& scope, ObjectInfo info);
      ref_t resolveTypeIdentifier(Scope& scope, ustr_t identifier, SyntaxKey type,
         TypeResolveMode mode);
      TypeInfo resolveTypeTemplate(Scope& scope, SyntaxNode node,
         TypeAttributes& attributes, bool declarationMode, bool objectMode = false);

      ref_t resolveTemplate(ModuleScopeBase& moduleScope, ref_t templateRef, ref_t elementRef, bool nullableElement, bool declarationMode);
      //ref_t resolveClosure(Scope& scope, mssg_t closureMessage, ref_t outputRef);
      ref_t resolveStateMachine(Scope& scope, ref_t templateRef, ref_t stateRef);
      ref_t resolveWrapperTemplate(ModuleScopeBase& moduleScope, ref_t elementRef, bool nillable, bool declarationMode);
      ref_t resolveOutWrapperTemplate(ModuleScopeBase& moduleScope, ref_t elementRef, bool nillable, bool declarationMode);
      ref_t resolveArrayTemplate(ModuleScopeBase& moduleScope, ref_t elementRef, bool nullableElement, bool declarationMode, bool constAttr);
      //ref_t resolveNullableTemplate(ModuleScopeBase& moduleScope, ustr_t ns, ref_t elementRef, bool declarationMode);
      ref_t resolveArgArrayTemplate(ModuleScopeBase& moduleScope, ref_t elementRef, bool declarationMode);
      ref_t resolveTupleClass(Scope& scope, SyntaxNode node, ArgumentsInfo& items);

      int resolveSize(Scope& scope, SyntaxNode node);
      TypeInfo resolveTypeAttribute(Scope& scope, SyntaxNode node, TypeAttributes& attributes,
         TypeResolveMode mode);
      TypeInfo resolveTypeScope(Scope& scope, SyntaxNode node, TypeAttributes& attributes,
         TypeResolveMode mode);
      TypeInfo resolveStrongTypeAttribute(Scope& scope, SyntaxNode node, TypeResolveMode mode);

      ref_t retrieveTemplate(NamespaceScope& scope, SyntaxNode node, List<SyntaxNode>& parameters,
         ustr_t prefix, SyntaxKey argKey, ustr_t postFix);
      ref_t retrieveBlock(NamespaceScope& scope, SyntaxNode node);

      static mssg_t resolveOperatorMessage(ModuleScopeBase* scope, int operatorId);

      bool isCompatible(Scope& scope, ObjectInfo source, ObjectInfo target, bool resolvePrimitives = true, bool imgnoreNil = true);

      bool isDefaultOrConversionConstructor(Scope& scope, mssg_t message, bool internalOne, bool& isProtectedDefConst);

      bool importParameterizedTemplate(Scope& scope, SyntaxNode node, SyntaxNode target);
      bool importTemplate(Scope& scope, SyntaxNode node, SyntaxNode target, bool weakOne);
      bool includeBlock(Scope& scope, SyntaxNode node, SyntaxNode target);
      bool importInlineTemplate(Scope& scope, SyntaxNode node, ustr_t postfix, SyntaxNode target);
      bool importMemberTemplate(Scope& scope, SyntaxNode node, ustr_t postfix, SyntaxNode& target);
      void importCode(Scope& scope, SyntaxNode node, SyntaxNode& importNode);

      void injectLocalLoadingForYieldMethod(BuildTreeWriter& writer, ClassScope* classScope, CodeScope& codeScope);
      void injectSpecialArgumentInfo(BuildTreeWriter& writer, MethodScope& scope);
      void injectInplaceConstructors(ClassScope& classClassScope, ClassScope& classScope, SyntaxNode node);

      void injectNestedExtension(SyntaxNode extNode);
      void injectNestedTemplateExtension(SyntaxNode extNode);

      void readFieldAttributes(ClassScope& scope, SyntaxNode node, FieldAttributes& attrs, bool declarationMode);

      static int allocateLocalAddress(Scope& scope, int size, bool binaryArray);

      static bool isClassClassOperation(Scope& scope, ObjectInfo target);

      static bool isProxy(Scope& scope, SyntaxNode node);

      ref_t declareMultiType(Scope& scope, SyntaxNode& node, ref_t elementRef);

      void declareClassAttributes(ClassScope& scope, SyntaxNode node, ref_t& fldeclaredFlagsags, bool& externalOp);

      void declareTemplateAttributes(TemplateScope& scope, SyntaxNode node, IdentifierString& postfix);
      void declareSymbolAttributes(SymbolScope& scope, SyntaxNode node, bool identifierDeclarationMode);
      void declareFieldAttributes(ClassScope& scope, SyntaxNode node, FieldAttributes& mode);
      void declareMethodAttributes(MethodScope& scope, SyntaxNode node, bool exensionMode);
      void declareArgumentAttributes(MethodScope& scope, SyntaxNode node, TypeInfo& typeInfo, bool declarationMode);
      void declareDictionaryAttributes(Scope& scope, SyntaxNode node, TypeInfo& typeInfo, bool& superMode);
      void declareExpressionAttributes(Scope& scope, SyntaxNode node, TypeInfo& typeInfo, ExpressionAttributes& mode);

      static ustr_t retrieveDictionaryOwner(Scope& scope, ustr_t properName, ustr_t defaultPrefix, ExpressionAttribute mode);

      bool declareImport(Scope& scope, SyntaxNode node);

      void declareDictionary(Scope& scope, SyntaxNode node, Visibility visibility,
         Scope::ScopeLevel level, bool shareMode);

      void declareSubClass(ClassScope& ownerScope, SyntaxNode node);
      void declareSubExtensionTemplate(ClassScope& ownerScope, SyntaxNode node);

      void declareVMT(ClassScope& scope, SyntaxNode node, bool& withConstructors, bool& withDefaultConstructor,
         bool yieldMethodNotAllowed, bool staticNotAllowed, bool templateBased);

      void registerTemplateSignature(TemplateScope& scope, SyntaxNode node, IdentifierString& signature);
      void registerExtensionTemplateMethod(TemplateScope& scope, SyntaxNode& node);
      void registerExtensionTemplate(TemplateScope& scope, SyntaxNode& node);

      void saveTemplate(TemplateScope& scope, SyntaxNode& node);
      void saveNamespaceInfo(SyntaxNode node, NamespaceScope* nsScope, bool outerMost);

      void declareTemplate(TemplateScope& scope, SyntaxNode& node);

      void declareTemplateClass(TemplateScope& scope, SyntaxNode& node);
      void declareTemplateCode(TemplateScope& scope, SyntaxNode& node);

      InheritResult inheritClass(ClassScope& scope, ref_t parentRef/*, bool ignoreFields*/, bool ignoreSealed);

      void checkMethodDuplicates(ClassScope& scope, SyntaxNode node, mssg_t message,
         mssg_t publicMessage, bool protectedOne, bool internalOne);

      void checkUnassignedVariables(MethodScope& scope, SyntaxNode node);

      ref_t generateConstant(Scope& scope, ObjectInfo& info, ref_t reference, bool saveScope = true);

      mssg_t defineOutRefMethod(ClassScope& scope, SyntaxNode node, bool isExtension);
      mssg_t defineOutRefMethod(ClassScope& scope, mssg_t message, TypeInfo outputTypeInfo, bool isExtensionOrFunction);

      void verifyMultimethods(Scope& scope, SyntaxNode node, SyntaxKey methodKey, ClassInfo& info, VirtualMethodList& implicitMultimethods);

      bool generateClassField(ClassScope& scope, FieldAttributes& attrs, ustr_t name, int sizeHint,
         TypeInfo typeInfo, bool singleField);

      bool declareMemberPostfix(Scope& scope, SyntaxNode current, SyntaxNode& target, ustr_t postfix);

      void declareFieldMetaInfo(FieldScope& scope, SyntaxNode node);
      void declareFieldMetaInfos(ClassScope& scope, SyntaxNode node);

      void defineOptMethodAttributes(ClassScope& scope, SyntaxNode current);

      void generateClassFlags(ClassScope& scope, ref_t declaredFlags);
      void generateParamNameInfo(ClassScope& scope, SyntaxNode node, mssg_t message);
      void generateMethodAttributes(ClassScope& scope, SyntaxNode node,
         MethodInfo& methodInfo, bool abstractBased);
      void generateMethodDeclaration(ClassScope& scope, SyntaxNode node, bool closed, bool hideDuplicate);
      void generateMethodDeclarations(ClassScope& scope, SyntaxNode node, SyntaxKey methodKey, bool closed);
      DeclResult checkAndGenerateClassField(ClassScope& scope, /*SyntaxNode node, */ustr_t name, FieldAttributes& attrs, bool singleField);
      void generateClassStaticField(ClassScope& scope, SyntaxNode node, FieldAttributes& attrs);
      void generateClassFields(ClassScope& scope, SyntaxNode node, bool singleField);
      void generateClassDeclaration(ClassScope& scope, SyntaxNode node, ref_t declaredFlags);

      DeclarationError declareVariable(Scope& scope, ustr_t identifier, TypeInfo typeInfo, ObjectInfo& variable, int& size,
         ExprScope* exprScope, CodeScope* codeScope, MethodScope* methodScope);
      bool declareVariable(Scope& scope, SyntaxNode terminal, TypeInfo typeInfo, bool ignoreDuplicate);

      void markYieldVariable(Scope& scope, ref_t localOffset);

      void declareClassParent(ref_t parentRef, ClassScope& scope, SyntaxNode node);

      int resolveArraySize(Scope& scope, SyntaxNode node);

      void declareParameter(MethodScope& scope, SyntaxNode node, bool withoutWeakMessages,
         bool declarationMode, bool& variadicMode, bool& weakSignature, bool& noSignature,
         pos_t& paramCount, ref_t* signature, size_t& signatureLen, bool& nillable);

      //ref_t declareClosureParameters(MethodScope& methodScope, SyntaxNode argNode);

      void declareParameters(MethodScope& scope, SyntaxNode node, bool withoutWeakMessages, bool declarationMode,
         bool& variadicMode, bool& weakSignature, bool& noSignature, pos_t& paramCount, size_t& signatureLen, ref_t* signature);
      void declareVMTMessage(MethodScope& scope, SyntaxNode node, bool withoutWeakMessages, bool declarationMode, bool templateBasedMode);
      void declareClosureMessage(MethodScope& scope, SyntaxNode node);
      void declareIteratorMessage(MethodScope& scope/*, SyntaxNode node*/);

      void initializeMethod(ClassScope& scope, MethodScope& methodScope, SyntaxNode current);

      void declareSymbolMetaInfo(SymbolScope& scope, SyntaxNode node);
      void declareShortcutMetaInfo(Scope& scope, SyntaxNode node);
      void declareImportedMetaInfo(Scope& scope, SyntaxNode node, ustr_t ns);

      void declareInvoker(ClassInfo& info, mssg_t targetMssg, MethodInfo& methodInfo, bool abstractOne, ref_t newHints);
      void declareByRefHandler(ClassInfo& info, mssg_t message, bool abstractOne);
      void declareAsyncInvoker(ClassInfo& info, mssg_t asyncFunction);

      void declareMetaInfo(Scope& scope, SyntaxNode node);
      void declareMethodMetaInfo(MethodScope& scope, SyntaxNode node);
      void declareMethod(MethodScope& scope, SyntaxNode node, bool abstractMode,
         bool staticNotAllowed, bool yieldMethodNotAllowed);

      void declareSymbol(SymbolScope& scope, SyntaxNode node);

      void copyParentNamespaceExtensions(NamespaceScope& source, NamespaceScope& target);

      void declareModuleIdentifiers(ModuleScopeBase* moduleScope, SyntaxNode node, ExtensionMap* outerExtensionList);
      bool declareModule(ModuleScopeBase* moduleScope, SyntaxNode node, ExtensionMap* outerExtensionList, bool& repeatMode, bool forced);

      void inheritStaticMethods(ClassScope& scope, SyntaxNode classNode);

      void addExtensionMessage(Scope& scope, mssg_t message, ref_t extRef, mssg_t strongMessage,
         bool internalOne);
      void addExtensionTemplateMessage(Scope& scope, mssg_t message, ustr_t pattern, bool internalOne);

      void declareExtension(ClassScope& scope, mssg_t message, bool internalOne);

      void declareModuleExtensionDispatcher(NamespaceScope& scope, SyntaxNode node);

      void warnOnUnassignedLocal(/*SyntaxNode node, */CodeScope& scope, int level);
      void warnOnUnassignedParameter(SyntaxNode node, Scope& scope, ustr_t paramName);

      ObjectInfo evalOperation(Interpreter& interpreter, Scope& scope, ObjectInfo loperand,
         ObjectInfo roperand, ObjectInfo ioperand, ref_t operator_id, ref_t argCount);
      ObjectInfo evalOperation(Interpreter& interpreter, Scope& scope, SyntaxNode node, ref_t operator_id, bool ignoreErrors = false);
      ObjectInfo evalBoolOperation(Interpreter& interpreter, Scope& scope, SyntaxNode node, ref_t operator_id, bool ignoreErrors = false);
      ObjectInfo evalExpression(Interpreter& interpreter, Scope& scope, SyntaxNode node, TypeInfo targetInfo, bool ignoreErrors = false, bool resolveMode = true);
      ObjectInfo evalObject(/*Interpreter& interpreter, */Scope& scope, SyntaxNode node, ExpressionAttribute exprMode = ExpressionAttribute::None);
      ObjectInfo evalCollection(Interpreter& interpreter, Scope& scope, SyntaxNode node, TypeInfo targetInfo, bool anonymousOne, bool ignoreErrors);
      ObjectInfo evalPropertyOperation(Interpreter& interpreter, Scope& scope, SyntaxNode node, bool ignoreErrors);
      ObjectInfo evalExprValueOperation(Interpreter& interpreter, Scope& scope, SyntaxNode node, bool ignoreErrors);
      ObjectInfo evalSizeOperation(Interpreter& interpreter, Scope& scope, SyntaxNode node, bool ignoreErrors, bool metaMode = false);
      ObjectInfo evalGetter(/*Interpreter& interpreter, */Scope& scope, SyntaxNode node/*, bool ignoreErrors*/);

      SyntaxNode evalSwitch(Interpreter& interpreter, Scope& scope, SyntaxNode current, ObjectInfo loperand);

      ObjectInfo evalExpression(MetaScope& scope, SyntaxNode node);
      void evalStatement(MetaScope& scope, SyntaxNode node);

      static void addBreakpoint(BuildTreeWriter& writer, SyntaxNode node, BuildKey bpKey);

      bool evalInitializers(ClassScope& scope, SyntaxNode node);
      bool evalClassConstant(ustr_t constName, ClassScope& scope, SyntaxNode node, ObjectInfo& constInfo);
      bool evalAccumClassConstant(ustr_t constName, ClassScope& scope, SyntaxNode node, ObjectInfo& constInfo);

      ref_t compileExtensionDispatcher(BuildTreeWriter& writer, NamespaceScope& scope, mssg_t genericMessage,
         ref_t outputRef, bool withDebugInfo);

      void writeParameterDebugInfo(BuildTreeWriter& writer, Scope& scope, int size, TypeInfo typeInfo,
         ustr_t name, int index);
      void writeInlineFieldDebugInfo(BuildTreeWriter& writer, int fieldIndex, int selfIndex);
      void writeMethodDebugInfo(BuildTreeWriter& writer, MethodScope& scope, bool withSelf, bool withInlineFields);
      void writeMessageInfo(BuildTreeWriter& writer, MethodScope& scope);

      void compileInlineInitializing(BuildTreeWriter& writer, ClassScope& classScope, SyntaxNode node);

      static ObjectInfo convertIntLiteral(Scope& scope, SyntaxNode node, ObjectInfo source, ref_t targetRef, bool ignoreError = false);

      bool compileSymbolConstant(SymbolScope& scope, ObjectInfo retVal);

      ObjectInfo defineTerminalInfo(Scope& scope, SyntaxNode node, TypeInfo declaredTypeInfo,
         TerminalAttributes& terminalAttrs, bool& invalid, ExpressionAttribute attrs);

      ObjectInfo mapStringConstant(Scope& scope, SyntaxNode node);
      ObjectInfo mapWideStringConstant(Scope& scope, SyntaxNode node);
      ObjectInfo mapCharacterConstant(Scope& scope, SyntaxNode node);
      ObjectInfo mapConstant(Scope& scope, SyntaxNode node);
      ObjectInfo mapIntConstant(Scope& scope, SyntaxNode node, int radix);
      ObjectInfo mapUIntConstant(Scope& scope, SyntaxNode node, int radix);
      ObjectInfo mapLongConstant(Scope& scope, SyntaxNode node, int radix);
      ObjectInfo mapFloat64Or32Constant(Scope& scope, SyntaxNode node);
      ObjectInfo mapTerminal(Scope& scope, SyntaxNode node, TypeInfo typeInfo, ExpressionAttribute attrs);
      ObjectInfo mapMessageConstant(Scope& scope, SyntaxNode node, ref_t actionRef);
      ObjectInfo mapExtMessageConstant(Scope& scope, SyntaxNode node, ref_t actionRef, ref_t extension);

      ObjectInfo mapExprValue(Scope& scope, SyntaxNode node, ExpressionAttributes mode);
      ObjectInfo mapObject(Scope& scope, SyntaxNode node, ExpressionAttributes mode);

      ObjectInfo compileRootExpression(BuildTreeWriter& writer, CodeScope& scope, SyntaxNode node,
         ExpressionAttribute mode);
      ObjectInfo compileRetExpression(BuildTreeWriter& writer, CodeScope& scope, SyntaxNode node,
         ExpressionAttribute mode);
      //ObjectInfo compileRetConstant(BuildTreeWriter& writer, CodeScope& codeScope, SyntaxNode node,
      //   ExpressionAttribute mode);
      //ObjectInfo compileNestedExpression(BuildTreeWriter& writer, InlineClassScope& scope, ExprScope& ownerScope,
      //   ExpressionAttribute mode, ArgumentsInfo* updatedOuterArgs);

      void compileMultidispatch(BuildTreeWriter& writer, CodeScope& codeScope, ClassScope& classcope,
         SyntaxNode node, bool implicitMode);
      void compileDirectResendCode(BuildTreeWriter& writer, /*CodeScope& codeScope, */SyntaxNode node);
      void compileDispatchCode(BuildTreeWriter& writer, CodeScope& codeScope, SyntaxNode node);
      void compileDispatchProberCode(BuildTreeWriter& writer, CodeScope& codeScope, SyntaxNode node);
      void compileConstructorDispatchCode(BuildTreeWriter& writer, CodeScope& codeScope, ClassScope& classClassScope, SyntaxNode node);
      void compileByRefHandlerInvoker(BuildTreeWriter& writer, MethodScope& scope, CodeScope& codeScope,
         mssg_t handler, ref_t targetRef, bool withDebugInfo);
      void compileAsyncInvoker(BuildTreeWriter& writer, MethodScope& methodScope, CodeScope& codeScope, mssg_t asyncFunction);

      void compileRedirectDispatcher(BuildTreeWriter& writer, MethodScope& scope, CodeScope& codeScope, SyntaxNode node,
         bool withGenerics, bool withDebugInfo);
      void compileProxyDispatcher(BuildTreeWriter& writer, CodeScope& codeScope, SyntaxNode node);

      ObjectInfo compileResendCode(BuildTreeWriter& writer, CodeScope& codeScope, ObjectInfo source, SyntaxNode node, bool withDebugInfo);
      ObjectInfo compileRedirect(BuildTreeWriter& writer, CodeScope& codeScope, SyntaxNode node, ref_t outputRef, bool withDebugInfo);
      ObjectInfo compileCode(BuildTreeWriter& writer, CodeScope& codeScope, SyntaxNode node, bool closureMode, bool noDebugInfoMode = false);

      void beginMethod(BuildTreeWriter& writer, MethodScope& scope, SyntaxNode node, BuildKey scopeKey,
         bool withDebugInfo);
      void endMethod(BuildTreeWriter& writer, MethodScope& scope);

      void compileMethodCode(BuildTreeWriter& writer, ClassScope* classScope, MethodScope& scope, CodeScope& codeScope,
         SyntaxNode node, bool newFrame, bool withDebugInfo);
      void compileConstructorCode(BuildTreeWriter& writer, SyntaxNode node, SyntaxNode current, MethodScope& scope,
         CodeScope& codeScope, ClassScope& classClassScope, bool isDefConvConstructor, ref_t classFlags, bool newFrame);
      void compileInplaceDefConstructorCode(BuildTreeWriter& writer, SyntaxNode current, SyntaxNode methodNode, MethodScope& scope,
         CodeScope& codeScope, ClassScope& classClassScope/*, ref_t classFlags, bool newFrame*/);
      void compileDefConvConstructorCode(BuildTreeWriter& writer, MethodScope& scope,
         /*SyntaxNode node, */bool& newFrame);

      void declareByRefHandler(MethodScope& privateScope, MethodScope& invokerScope);

      mssg_t declareInplaceConstructorHandler(mssg_t message, MethodInfo& methodInfo, ClassScope& classScope, ClassScope& classClassScope);
      mssg_t compileInplaceConstructorHandler(BuildTreeWriter& writer, MethodScope& invokerScope,
         ClassScope& classClassScope, SyntaxNode current, SyntaxNode methodNode, mssg_t handler);
      void compileByRefHandler(BuildTreeWriter& writer, MethodScope& invokerScope, SyntaxNode node,
         mssg_t byRefHandler);
      void compileByRefRedirectHandler(BuildTreeWriter& writer, MethodScope& invokerScope, SyntaxNode node,
         mssg_t byRefHandler);

      void compileDispatcherMethod(BuildTreeWriter& writer, MethodScope& scope, SyntaxNode node,
         bool withGenerics, bool withOpenArgGenerics);
      void compileDispatchAndCastMethod(BuildTreeWriter& writer, MethodScope& scope, SyntaxNode node);
      void compileInitializerMethod(BuildTreeWriter& writer, MethodScope& scope, SyntaxNode classNode);
      void compileStaticInitializerMethod(BuildTreeWriter& writer, ClassScope& scope, SyntaxNode classNode);
      //void compileClosureMethod(BuildTreeWriter& writer, MethodScope& scope, SyntaxNode node);
      void compileIteratorMethod(BuildTreeWriter& writer, MethodScope& scope, SyntaxNode node, bool withDebugInfo);
      //void compileExpressionMethod(BuildTreeWriter& writer, MethodScope& scope, SyntaxNode node);
      void compileAbstractMethod(BuildTreeWriter& writer, MethodScope& scope, SyntaxNode node, bool abstractMode);
      void compileMethodInvoker(BuildTreeWriter& writer, MethodScope& scope, SyntaxNode node, bool withDebugInfo);
      void compileMethod(BuildTreeWriter& writer, MethodScope& scope, SyntaxNode node, bool withDebugInfo);
      void compileYieldMethod(BuildTreeWriter& writer, MethodScope& scope, SyntaxNode node, bool withDebugInfo);
      void compileAsyncMethod(BuildTreeWriter& writer, MethodScope& scope, SyntaxNode node, bool withDebugInfo);
      void compileConstructor(BuildTreeWriter& writer, MethodScope& scope, ClassScope& classClassScope,
         SyntaxNode node, bool abstractMode);
      void compileCustomDispatcher(BuildTreeWriter& writer, ClassScope& scope);
      void compileNestedClass(BuildTreeWriter& writer, ClassScope& scope, SyntaxNode node, ref_t parentRef);
      void compileStatemachineClass(BuildTreeWriter& writer, StatemachineClassScope& scope, SyntaxNode node, ref_t parentRef, bool withDebugInfo);

      void compileExternalCallback(BuildTreeWriter& writer, SymbolScope& symbolScope, SyntaxNode node);

      void compileVMT(BuildTreeWriter& writer, ClassScope& scope, SyntaxNode node,
         bool exclusiveMode = false, bool ignoreAutoMultimethod = false);
      void compileClassVMT(BuildTreeWriter& writer, ClassScope& classClassScope, ClassScope& scope, SyntaxNode node);

      void compileSymbol(BuildTreeWriter& writer, SymbolScope& scope, SyntaxNode node);
      void compileClassSymbol(BuildTreeWriter& writer, ClassScope& scope);
      void compileClass(BuildTreeWriter& writer, ClassScope& scope, SyntaxNode node);
      void compileClassClass(BuildTreeWriter& writer, ClassScope& classClassScope, ClassScope& scope, SyntaxNode node);

      void compileNamespace(BuildTreeWriter& writer, NamespaceScope& ns, SyntaxNode node);

      static SyntaxNode addStaticInitializerMethod(ClassScope& scope, SyntaxNode node);
      ref_t compileStaticAssigning(ClassScope& scope, SyntaxNode node);

      void recreateFieldType(ClassScope& scope, SyntaxNode node, ustr_t fieldName);
      void validateClassFields(ClassScope& scope, SyntaxNode node);

      void validateScope(ModuleScopeBase* moduleScope);
      void validateSuperClass(ClassScope& scope, SyntaxNode node) const;
      void validateType(Scope& scope, ref_t typeRef, SyntaxNode node, bool ignoreUndeclared);

      void injectVirtualCode(SyntaxNode classNode, ClassScope& scope, bool interfaceBased);
      void injectVirtualMultimethod(SyntaxNode classNode, SyntaxKey methodType, Scope& scope,
         ref_t targetRef, ClassInfo& info, mssg_t multiMethod, int nillableArgs);

      void injectVirtualMethods(SyntaxNode classNode, SyntaxKey methodType, Scope& scope,
         ref_t targetRef, ClassInfo& info, VirtualMethodList& implicitMultimethods);
      void declareVirtualMethods(/*SyntaxNode classNode, SyntaxKey methodType, Scope& scope,
         ref_t targetRef, */ClassInfo& info, VirtualMethodList& implicitMultimethods);

      void injectInitializer(SyntaxNode classNode, SyntaxKey methodType, mssg_t message);

      bool injectVirtualStrongTypedMultimethod(SyntaxNode classNode, SyntaxKey methodType, Scope& scope,
         mssg_t message, mssg_t resendMessage, TypeInfo outputInfo, Visibility visibility, bool isExtension, int nillableArgs, bool isSealed);
//      bool injectVirtualStrongTypedVariadicMultimethod(SyntaxNode classNode, SyntaxKey methodType, ModuleScopeBase& scope,
//         mssg_t message, mssg_t resendMessage, ref_t outputRef, Visibility visibility, bool isExtension);

      void injectVirtualMultimethod(SyntaxNode classNode, SyntaxKey methodType, Scope& scope,
         ref_t targetRef, ClassInfo& classInfo, mssg_t message, bool inherited, TypeInfo outputInfo, Visibility visibility, int nillableArgs);
      void injectVirtualMultimethod(SyntaxNode classNode, SyntaxKey methodType, Scope& scope, mssg_t message,
         mssg_t resendMessage, ref_t resendTarget, TypeInfo outputInfo, Visibility visibility, bool isExtension, bool isSealed);

      void injectVirtualTryDispatch(SyntaxNode classNode, SyntaxKey methodType, ClassInfo& info,
         mssg_t message, mssg_t dispatchMessage, bool inherited);
      void injectVirtualTryDispatch(SyntaxNode classNode, SyntaxKey methodType, mssg_t message, mssg_t dispatchMessage, ref_t resendTarget);

      void injectDefaultConstructor(ClassScope& scope, SyntaxNode node,
         bool protectedOne, bool withClearOption);

      void addVariableInfo(BuildNode node, Scope& codeScope, ustr_t name, Parameter& parameter);
      void injectVariablesInfo(BuildNode node, CodeScope& codeScope);

      void injectInterfaceDispatch(Scope& scope, SyntaxNode node, ref_t parentRef);

      void injectVirtualDispatchMethod(Scope& scope, SyntaxNode classNode, mssg_t message, TypeInfo outputType, int nillableArgs,
         SyntaxNode targetTerminalNode);
      void injectMethodInvoker(Scope& scope, SyntaxNode classNode, mssg_t message, SyntaxKey targetKey, ustr_t targetArg);

      void injectStrongRedirectMethod(Scope& scope, SyntaxNode node, SyntaxKey methodType, ref_t reference, mssg_t message,
         mssg_t redirectMessage, TypeInfo outputInfo);

      void callInitMethod(Expression& expression, SyntaxNode node, ClassInfo& info, ref_t reference);

      void generateOverloadListMember(ModuleScopeBase& scope, ref_t listRef, ref_t classRef,
         mssg_t messageRef, MethodHint type) override;

      void createPackageInfo(ModuleScopeBase* moduleScope, ManifestInfo& manifestInfo);

   public:
      void setOptimizationMode(int optMode)
      {
         _optMode = optMode != 0;
         _tapeOptMode = optMode > optLow;
      }

      void setMethodParamInfo(bool flag)
      {
         _withMethodParamInfo = flag;
      }

      void setConditionalBoxing(bool flag)
      {
         _withConditionalBoxing = flag;
      }

      void setEvaluateOp(bool flag)
      {
         _evaluateOp = flag;
      }

      bool checkStrictTypeFlag() const
      {
         return _strictTypeEnforcing;
      }
      void setStrictTypeFlag(bool flag)
      {
         _strictTypeEnforcing = flag;
      }

      bool checkNullableTypeFlag() const
      {
         return _nullableTypeWarning;
      }
      void setNullableTypeFlag(bool flag)
      {
         _nullableTypeWarning = flag;
      }

      void setStrictMappingFlag(bool flag)
      {
         _strictMapping = flag;
      }

      void setVerboseOn()
      {
         _verbose = true;
      }

      void setNoValidation()
      {
         _noValidation = true;
      }

      void setDebugMode(bool debugMode)
      {
         _withDebugInfo = debugMode;
      }

      void setHiddenDeclarationMode(bool mode)
      {
         _checkHiddenDeclaration = mode;
      }

      void prepare(ModuleScopeBase* moduleScope, ForwardResolverBase* forwardResolver,
         ManifestInfo& manifestInfo);
      bool declare(ModuleScopeBase* moduleScope, SyntaxTree& input, ExtensionMap* outerExtensionList);
      void compile(ModuleScopeBase* moduleScope, SyntaxTree& input, BuildTree& output, ExtensionMap* outerExtensionList);

      void injectVirtualReturningMethod(Scope& scope, SyntaxNode classNode,
         mssg_t message, ustr_t retVar, TypeInfo outputTypeInfo);
      void injectCastDispacher(Scope& scope, SyntaxNode classNode, mssg_t message, ref_t targetRef);

      ref_t resolvePrimitiveType(ModuleScopeBase& moduleScope, TypeInfo typeInfo,
         bool declarationMode = false) override;

      ref_t generateExtensionTemplate(ModuleScopeBase& scope, ref_t templateRef, size_t argumentLen, ref_t* arguments,
         /*ustr_t ns, */ExtensionMap* outerExtensionList) override;

      Compiler(
         PresenterBase* presenter,
         ErrorProcessor* errorProcessor,
         TemplateProssesorBase* templateProcessor,
         CompilerLogic* compilerLogic);
   };
}

#endif
