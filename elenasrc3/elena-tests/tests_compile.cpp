/*
* AccessPrivateFieldTest:
* ----------------------
* 
* AccessParentPrivateFieldTest:
* -----------------------------
* 
* CallingIndexedMethodTest:
* -------------------------
*
* interface X
* {
*    int calc(int arg)
*     = arg + 2;
* }
* 
* singleton Y : X {}
* {
*   int ret := Y.calc(3); // Must be indexed call
* }
* 
* DuplicateBoxingTest:
* --------------------
*   int x : = 2;
*   Helper.testArg2({ ^ x }, { ^ x });
* 
* GeneratingByRefHandler
* ----------------------
* check if ByRefHandler was properly generated
* 
* class A
* {
*   int incSum(int arg1) 
*      = arg1 + 1;
* }
* 
* GeneratingByRefHandlerInvoker
* -----------------------------
* check if ByRefHandlerInvoker was properly generated
*
* class A
* {
*   int incSum(int arg1)
*      = arg1 + 1;
* }
*
*
* RetoverloadHandlerInvoker
* -----------------------------
* check if retoverload method was properly called
*
* A;
*
* public singleton Tester
* {
*    getValue()
*       = self;
*
*    retoverload A getValue()
*       = new A();
* }
*
* public Program()
* {
*    A a := Tester.getValue();
* }
*
* Calling retoverload method in a returning expression
* ----------------------------------------------------
* 
* A;
* 
* B
* {
*     retoverload A get() = default;
* }
* 
* singleton Tester
* {
*    A test(B b) = b.get();
* }
* 
*/





#include "pch.h"
// ------------------------------------------------
#include "serializer.h"
#include "bcwriter.h"

#include "compile_tests.h"
#include "scenario_consts.h"

using namespace elena_lang;

// ==== Tests Scenarios ===

constexpr auto PrivateField_Scenario1 = "class (nameattr (identifier \"A\" ())field (attribute -2147467262 ()nameattr (identifier \"_x\" ()))method (nameattr (identifier \"setX\" ())code (expression (assign_operation (object (identifier \"_x\" ())expression (object (integer \"2\" ())))))))class (nameattr 62 (identifier \"B\" ())parent (type (identifier \"A\" ()))method (nameattr (identifier \"setParentX\" ())code (expression (assign_operation (object (identifier \"_x\" ())expression (object (integer \"2\" ())))))))";

constexpr auto CallingIndexedethodFromSealed_Scenario1 = "expression (assign_operation (object (type (identifier \"IntNumber\" ())identifier \"ret\" ())expression (message_operation (object (identifier \"Y\" ())message (identifier \"calc\" ())expression (object (integer \"3\" ())))))";

constexpr auto CallingIndexedethod_Scenario1 = "expression ( code ( expression ( object (type (identifier \"X\" ())identifier \"x\" ())) expression (message_operation (object (identifier \"x\" ())message (identifier \"calc\" ())expression (object (integer \"3\" ())))))";

constexpr auto CallingSealedByRefDeclaredInParent_Scenario1 = "expression (assign_operation (object (type (identifier \"IntNumber\" ())identifier \"n\" ())expression (message_operation (object (identifier \"A\" ())message (identifier \"foo\" ())expression (object (integer \"1\" ()))))))";

constexpr auto DuplicateBoxing_Scenario1 = "expression (code (expression (assign_operation (object (type (identifier \"IntNumber\" ())identifier \"x\" ())expression (object (integer \"2\" ()))))expression (message_operation (object (identifier \"Tester\" ())message (identifier \"testArg2\" ())expression (closure (code (returning (expression (object (identifier \"x\" ()))))))expression (closure (code (returning (expression (object (identifier \"x\" ()))))))))))";

constexpr auto RetoverloadHandler_Scenario1 = "class (nameattr (identifier \"A\" ())) class (attribute -2147467263 () attribute -2147479546 () nameattr (identifier \"Tester\" ())method (nameattr (identifier \"getValue\" ())returning (expression (object (identifier \"self\" ())))) method (attribute -2147475446 () type (identifier \"A\" ())nameattr (identifier \"getValue\" ())returning (expression (message_operation (object (attribute -2147471342 () identifier \"A\" ()))))))";

constexpr auto RetoverloadHandlerInvoker_Scenario1 = "expression (assign_operation (object (type (identifier \"A\" ())identifier \"a\" ()) expression (message_operation (object (identifier \"Tester\" ()) message (identifier \"getValue\" ()))))))";

#ifdef _M_IX86

constexpr auto Build_CallingIndexedethod_Scenario1 = "int_literal 2 (value 3 ())saving_stack 1 ()local 1 ()saving_stack ()argument ()semi_direct_call_op 5122 (type 4 ()index_table_mode ())";

constexpr auto Build_CallingSealedByRefDeclaredInParent_Scenario1 = "byrefmark -8 () local_address -8 () saving_stack 2 () int_literal 2 (value 1 ()) saving_stack 1 () class_reference 5 () saving_stack () argument () direct_call_op 6915 (type 4 () index_table_mode ()) local_address -8 () copying -4 (size 4 ())";

constexpr auto Build_CallingIndexedethodFromSealed_Scenario1 = "byrefmark -8 () local_address -8 () saving_stack 2() int_literal 2 (value 3 ())saving_stack 1 ()class_reference 5 ()saving_stack ()argument ()direct_call_op 6915 (type 4 ()index_table_mode ())local_address -8 ()copying -4 (size 4 ())";
constexpr auto Build_DuplicateBoxing_Scenario1 = "int_literal 2 (value 2 ()) copying -4 (size 4 ())local_address -4 ()saving_stack ()create_struct 4 (type 2 ())copying_to_acc 1 (size 4 ())assigning 1 ()create_class 1 (type 6 ())assign_local_to_stack 1 ()set_imm_field ()assigning 2 ()create_class 1 (type 7 ())assign_local_to_stack 1 ()set_imm_field ()assigning 3 ()local 3 ()saving_stack 2 ()local 2 ()saving_stack 1 ()class_reference 3 ()saving_stack ()argument ()direct_call_op 4099 (type 3 ())";

constexpr auto Build_S_ByRefHandlerTest_Class = "class 4 (method 5891 (tape ( open_frame () assigning 1 () local -2 () saving_stack () int_literal 2 (value 1 ())saving_stack 1 ()intop -4 (operator_id 4 ())local_address -4 ()saving_stack ()local -3 ()copying_to_acc -3 (size 4 ()) going_to_eop ()close_frame ()exit ())reserved 3 ()reserved_n 4 ())method 4098 (tape (open_frame ()assigning 1 ()local_address -4 ()saving_stack 2 ()local -2 ()saving_stack 1 ()local 1 ()saving_stack ()argument ()semi_direct_call_op 5891 (type 4 ()index_table_mode ())local_address -4 ()saving_stack ()create_struct 4 (type 2 ())copying_to_acc 2 (size 4 ())assigning 2 ()local 2 ()close_frame ()exit ())reserved 5 ()reserved_n 4 ()))";

constexpr auto Build_RetoverloadHandlerInvoker_Scenario1 = "local 2 () assigning 3 () local_reference 3 () saving_stack 1 () class_reference 3 () saving_stack () argument () direct_call_op 4098 (type 3 ()) local 3 () assigning 2 () local 2 () assigning 1 ()";

constexpr auto Build_RetOverloadInRetExprTest_Scenario1 = "tape(open_frame ()assigning 1 ()local 2 ()assigning 3 ()local_reference 3 ()saving_stack 1 ()local -2 ()saving_stack ()argument ()call_op 1538 (type 3 ())local 3 ()assigning 2 ()local 2 () going_to_eop() close_frame ()exit ())reserved 5 ())";
constexpr auto Build_RetOverloadNillableRetExprTest_Scenario1 = "tape (open_frame ()assigning 1 ()local 3 ()assigning 4 ()local_reference 4 ()saving_stack 1 ()class_reference 4 ()saving_stack ()argument ()direct_call_op 2562 (type 4 ())local 4 ()assigning 3 ()local 3 ()assigning 2 ()local 1 ()close_frame ()exit ())reserved 6 ()))";

constexpr auto Build_AutoRangeSpreading_Scenario1 = "class_reference 3 ()saving_stack ()argument ()direct_call_op 3265 (type 3 ())assigning 1 ()class_reference 3 ()saving_stack 2 ()local 1 ()saving_stack 1 ()class_reference 4 ()saving_stack ()argument ()direct_call_op 4099 (type 7 ())";

constexpr auto Build_InlineOpTest_Scenario1 = "tape (open_frame ()assigning 1 ()local_address -4 ()loadingacc_to_index ()local_address -12 ()saving_index_to_acc -12 (size 4 ())local_address -8 ()loadingacc_to_index ()local_address -16 ()saving_index_to_acc -16 (size 4 ())local_address -12 ()saving_stack ()local_address -16 ()saving_stack 1 ()intcondop 10 (operator_id 10 ()true_const 32 ()false_const 33 ())assigning 2 ()local 1 ()close_frame ()exit ())reserved 4 ()reserved_n 16 ())";

constexpr auto Build_ArraySpread_Scenario1 = "tape (open_frame ()assigning 1 ()const_array_ref 10 ()assigning 2 ()local 2 ()saving_stack ()objarray_sop -4 (operator_id 6 ())loading_index -4 ()spread_arg 2 (value 1 ())class_reference 4 ()saving_stack ()loading_index -4 ()define_message 3586 ()argument ()call_op ()loading_index -4 ()free_varstack ()local 1 ()close_frame ()exit ())reserved 4 ()reserved_n 4 ())";

#elif _M_X64

constexpr auto Build_CallingIndexedethod_Scenario1 = "int_literal 2 (value 3 ())saving_stack 1 ()local 1 ()saving_stack ()argument ()semi_direct_call_op 5122 (type 4 ()index_table_mode ())";

constexpr auto Build_CallingSealedByRefDeclaredInParent_Scenario1 = "byrefmark -24 () local_address -24 () saving_stack 2 () int_literal 2 (value 1 ()) saving_stack 1 () class_reference 5 () saving_stack () argument () direct_call_op 6915 (type 4 () index_table_mode ()) local_address -24 () copying -8 (size 4 ())";

constexpr auto Build_CallingIndexedethodFromSealed_Scenario1 = "byrefmark -24 () local_address -24 () saving_stack 2() int_literal 2 (value 3 ())saving_stack 1 ()class_reference 5 ()saving_stack ()argument ()direct_call_op 6915 (type 4 ()index_table_mode ())local_address -24 ()copying -8 (size 4 ())";
constexpr auto Build_DuplicateBoxing_Scenario1 = "int_literal 2 (value 2 ()) copying -8 (size 4 ())local_address -8 ()saving_stack ()create_struct 4 (type 2 ())copying_to_acc 1 (size 4 ())assigning 1 ()create_class 1 (type 6 ())assign_local_to_stack 1 ()set_imm_field ()assigning 2 ()create_class 1 (type 7 ())assign_local_to_stack 1 ()set_imm_field ()assigning 3 ()local 3 ()saving_stack 2 ()local 2 ()saving_stack 1 ()class_reference 3 ()saving_stack ()argument ()direct_call_op 4099 (type 3 ())";

constexpr auto Build_S_ByRefHandlerTest_Class = "class 4 (method 5891 (tape ( open_frame () assigning 1 () local -2 () saving_stack () int_literal 2 (value 1 ())saving_stack 1 ()intop -8 (operator_id 4 ())local_address -8 ()saving_stack ()local -3 ()copying_to_acc -3 (size 4 ()) going_to_eop ()close_frame ()exit ())reserved 4 ()reserved_n 16 ())method 4098 (tape (open_frame ()assigning 1 ()local_address -8 ()saving_stack 2 ()local -2 ()saving_stack 1 ()local 1 ()saving_stack ()argument ()semi_direct_call_op 5891 (type 4 ()index_table_mode ())local_address -8 ()saving_stack ()create_struct 4 (type 2 ())copying_to_acc 2 (size 4 ())assigning 2 ()local 2 ()close_frame ()exit ())reserved 6 ()reserved_n 16 ()))";

constexpr auto Build_RetoverloadHandlerInvoker_Scenario1 = "local 2 () assigning 3 () local_reference 3 () saving_stack 1 () class_reference 3 () saving_stack () argument () direct_call_op 4098 (type 3 ()) local 3 () assigning 2 () local 2 () assigning 1 ()";

constexpr auto Build_RetOverloadInRetExprTest_Scenario1 = "tape(open_frame ()assigning 1 ()local 2 ()assigning 3 ()local_reference 3 ()saving_stack 1 ()local -2 ()saving_stack ()argument ()call_op 1538 (type 3 ())local 3 ()assigning 2 ()local 2 () going_to_eop() close_frame ()exit ())reserved 6 ())";
constexpr auto Build_RetOverloadNillableRetExprTest_Scenario1 = "tape (open_frame ()assigning 1 ()local 3 ()assigning 4 ()local_reference 4 ()saving_stack 1 ()class_reference 4 ()saving_stack ()argument ()direct_call_op 2562 (type 4 ())local 4 ()assigning 3 ()local 3 ()assigning 2 ()local 1 ()close_frame ()exit ())reserved 6 ()))";

constexpr auto Build_AutoRangeSpreading_Scenario1 = "class_reference 3 ()saving_stack ()argument ()direct_call_op 3265 (type 3 ())assigning 1 ()class_reference 3 ()saving_stack 2 ()local 1 ()saving_stack 1 ()class_reference 4 ()saving_stack ()argument ()direct_call_op 4099 (type 7 ())";

constexpr auto Build_InlineOpTest_Scenario1 = "tape (open_frame ()assigning 1 ()local_address -8 ()loadingacc_to_index ()local_address -40 ()saving_index_to_acc -40 (size 4 ())local_address -24 ()loadingacc_to_index ()local_address -48 ()saving_index_to_acc -48 (size 4 ())local_address -40 ()saving_stack ()local_address -48 ()saving_stack 1 ()intcondop 10 (operator_id 10 ()true_const 32 ()false_const 33 ())assigning 2 ()local 1 ()close_frame ()exit ())reserved 4 ()reserved_n 48 ())";

constexpr auto Build_ArraySpread_Scenario1 = "tape (open_frame ()assigning 1 ()const_array_ref 10 ()assigning 2 ()local 2 ()saving_stack ()objarray_sop -8 (operator_id 6 ())loading_index -8 ()spread_arg 2 (value 1 ())class_reference 4 ()saving_stack ()loading_index -8 ()define_message 3586 ()argument ()call_op ()loading_index -8 ()free_varstack ()local 1 ()close_frame ()exit ())reserved 4 ()reserved_n 16 ())";

#endif

// --- CompileScenarioTest ---

void CompileScenarioTest :: SetUp()
{
   CompileTest::SetUp();
}

void CompileScenarioTest :: runTest(ref_t targetRef, int exptectedError)
{
   // Arrange
   ModuleScopeBase* moduleScope = env.createModuleScope(true);
   moduleScope->buildins.superReference = 1;
   moduleScope->buildins.intReference = intReference;
   moduleScope->buildins.constructor_message =
      encodeMessage(moduleScope->module->mapAction(CONSTRUCTOR_MESSAGE, 0, false),
         0, FUNCTION_MESSAGE);

   moduleScope->aliases.add("int", intReference);

   Compiler* compiler = env.createCompiler();

   BuildTree output;
   BuildTreeWriter writer(output);
   Compiler::Namespace nsScope(compiler, moduleScope, TestErrorProcessor::getInstance(), nullptr, nullptr);

   // Act
   nsScope.declare(declarationNode.firstChild(), true);

   Compiler::Class classHelper(nsScope, targetRef, Visibility::Public, false);
   classHelper.load();
   Compiler::Method methodHelper(classHelper);

   SyntaxNode methodNode = findTargetNode(targetRef);
   int catchedError = 0;
   try
   {
      methodHelper.compile(writer, methodNode);
   }
   catch (TestException& ex) {
      catchedError = ex.code;
   }

   // Assess
   EXPECT_TRUE(exptectedError == catchedError);
}

SyntaxNode CompileScenarioTest :: findTargetNode(ref_t targetRef)
{
   return findClassNode(targetRef).findChild(SyntaxKey::Method);
}

SyntaxNode CompileScenarioTest :: findClassNode(ref_t targetRef)
{
   return SyntaxTree::gotoChild(declarationNode.firstChild(), SyntaxKey::Class, targetRef);
}

// --- CallPrivateConstructorDirectly ---

void AccessPrivateField :: SetUp()
{
   CompileScenarioTest::SetUp();

   LoadDeclarationScenario(S_DefaultNamespace_3, S_IntNumber, PrivateField_Scenario1);
}

TEST_F(AccessPrivateField, AccessPrivateFieldTest)
{
   runTest(3, 0);
}

TEST_F(AccessPrivateField, AccessParentPrivateFieldTest)
{
   runTest(4, 106);
}

// --- CallingIndexedethodFromSealed ---

void CallingIndexedMethodFromSealed::SetUp()
{
   ExprTest::SetUp();

   LoadDeclarationScenario(S_DefaultNamespace_2, S_IntNumber, S_IntRefeference, IndexedClass_Scenario1);
   SyntaxTreeSerializer::load(CallingIndexedethodFromSealed_Scenario1, exprNode);

   BuildTreeSerializer::load(Build_CallingIndexedethodFromSealed_Scenario1, buildNode);
}

TEST_F(CallingIndexedMethodFromSealed, CallingIndexedMethodTest)
{
   runBuildTest(true, false);
}

// --- CallingIndexedethod ---

void CallingIndexedMethod::SetUp()
{
   ExprTest::SetUp();

   LoadDeclarationScenario(S_DefaultNamespace_2, S_IntNumber, S_IntRefeference, IndexedClass_Scenario2);
   SyntaxTreeSerializer::load(CallingIndexedethod_Scenario1, exprNode);

   BuildTreeSerializer::load(Build_CallingIndexedethod_Scenario1, buildNode);
}

TEST_F(CallingIndexedMethod, CallingIndexedMethodTest)
{
   runBuildTest(true, false);
}

// --- CallingSealedByRefDeclaredInParent ---

void CallingSealedByRefDeclaredInParent::SetUp()
{
   ExprTest::SetUp();

   LoadDeclarationScenario(S_DefaultNamespace_2, S_IntNumber, S_IntRefeference, SealedByRefDeclaredInParent_Scenario1);
   SyntaxTreeSerializer::load(CallingSealedByRefDeclaredInParent_Scenario1, exprNode);

   BuildTreeSerializer::load(Build_CallingSealedByRefDeclaredInParent_Scenario1, buildNode);
}

TEST_F(CallingSealedByRefDeclaredInParent, CallingSealedByRefDeclaredInParentTest)
{
   runBuildTest(true, false);
}

// --- DuplicateBoxingTest ---

void DuplicateBoxingTest :: SetUp()
{
   ExprTest::SetUp();

   LoadDeclarationScenario(S_DefaultNamespace_2, S_IntNumber, Tester_2Args);
   SyntaxTreeSerializer::load(DuplicateBoxing_Scenario1, exprNode);

   BuildTreeSerializer::load(Build_DuplicateBoxing_Scenario1, buildNode);
}

TEST_F(DuplicateBoxingTest, DuplicateBoxingTest)
{
   runBuildTest(true, false, 1);
}

// --- GeneratingByRefHandler ---

void ByRefHandlerTest :: SetUp()
{
   checkTargetMessage = true;
   byRefTemplateRef = 0x80;

   intNumberRef = 2;
   intByRefRef = 3;

   targetRef = 4;

   MethodScenarioTest::SetUp();

   LoadDeclarationScenario(S_DefaultNamespace_2, S_IntNumber, S_IntRefeference, S_ByRefHandlerTest_Class);

   BuildTreeSerializer::load(Build_S_ByRefHandlerTest_Class, controlOutputNode);
}

BuildNode ByRefHandlerTest::getExpectedOutput(BuildNode node, int scenario)
{
   if (scenario <= 0)
      return {};

   BuildNode current = node != BuildKey::Method ? node.firstChild().firstChild() : node;
   while (current != BuildKey::None) {
      scenario--;
      if (!scenario)
         return current;

      current = current.nextNode();
   }

   return {};
}

SyntaxNode ByRefHandlerTest :: findTargetNode(int scenario)
{
   if (scenario <= 0)
      return {};
      
   SyntaxNode node = findClassNode();
   SyntaxNode current = node.firstChild();
   while (current != SyntaxKey::None) {
      if (current == SyntaxKey::Method) {
         scenario--;
         if (!scenario)
            return current;
      }
      current = current.nextNode();
   }

   return {};
}

TEST_F(ByRefHandlerTest, GeneratingByRefHandler)
{
   runTest(true, false, 1, 1);
}

// --- GeneratingByRefHandlerInvoker ---

TEST_F(ByRefHandlerTest, GeneratingByRefHandlerInvoker)
{
   runTest(true, false, 1, 2);
}

// --- RetoverloadHandlerInvoker ---

void RetoverloadHandlerTest :: SetUp()
{
   ExprTest::SetUp();

   LoadDeclarationScenario(S_DefaultNamespace_2, RetoverloadHandler_Scenario1);
   SyntaxTreeSerializer::load(RetoverloadHandlerInvoker_Scenario1, exprNode);

   BuildTreeSerializer::load(Build_RetoverloadHandlerInvoker_Scenario1, buildNode);
}

TEST_F(RetoverloadHandlerTest, RetoverloadHandlerInvoker)
{
   runBuildTest(true, false);
}

// --- RetOverloadInRetExpr ---

void RetOverloadInRetExprTest::SetUp()
{
   MethodScenarioTest::SetUp();

   LoadDeclarationScenario(S_DefaultNamespace_5, RetOverloadInRetExprTest_Scenario1);

   BuildTreeSerializer::load(Build_RetOverloadInRetExprTest_Scenario1, controlOutputNode);

   targetRef = 4;
}

TEST_F(RetOverloadInRetExprTest, RetOverloadInRetExpr)
{
   runTest();
}

// --- RetOverloadNullableRetExprTest ---

void RetOverloadNullableRetExprTest::SetUp()
{
   MethodScenarioTest::SetUp();

   LoadDeclarationScenario(S_DefaultNamespace_5, S_ARefeference2, RetOverloadNillableRetExprTest_Scenario1);

   BuildTreeSerializer::load(Build_RetOverloadNillableRetExprTest_Scenario1, controlOutputNode);

   targetRef = 5;
   argArrayTemplateRef = 3;
}

TEST_F(RetOverloadNullableRetExprTest, RetOverloadNillableRetExpr)
{
   runTest();
}

// --- AutoRangeSpreading ---

void AutoRangeSpreadingTest::SetUp()
{
   ExprTest::SetUp();

   LoadDeclarationScenario(S_DefaultNamespace_2, S_IntNumber, S_IntSingleton, S_ClassWithConstructor);
   SyntaxTreeSerializer::load(AutoRangeSpreading_Scenario1, exprNode);

   BuildTreeSerializer::load(Build_AutoRangeSpreading_Scenario1, buildNode);
}

TEST_F(AutoRangeSpreadingTest, AutoRangeSpreading)
{
   runBuildTest(true, false);
}

// --- ArraySpreadTest ---

void ArraySpreadTest :: SetUp()
{
   objArrayTemplateRef = 0x100;

   intNumberRef = 2;
   genericArrayRef = 3;
   targetRef = 5;

   MethodScenarioTest::SetUp();

   LoadDeclarationScenario(S_DefaultNamespace_2, S_IntNumber, S_ObjArray, ArraySpread_Scenario1);

   BuildTreeSerializer::load(Build_ArraySpread_Scenario1, controlOutputNode);
}

TEST_F(ArraySpreadTest, ArraySpread)
{
   runTest();
}

// --- InlineOpTest ---

void InlineOpTest :: SetUp()
{
   defineOperatorMessages = true;
   optMode = 1;

   intNumberRef = 2;
   boolTypeRef = 3;
   trueRef = 0x20;
   falseRef = 0x21;

   helperRef = 4;
   targetRef = 5;

   MethodScenarioExTest::SetUp();

   LoadDeclarationScenario(S_DefaultNamespace_2, S_IntNumber, S_BoolValue, InlineOp_Scenario1);

   BuildTreeSerializer::load(Build_InlineOpTest_Scenario1, controlOutputNode);
}

TEST_F(InlineOpTest, InlineOpTest)
{
   runTest();
}
