import extensions;

/*MyTest(x,y) : 
   testCase({arguments = $[ 1, 2 ] expected = 3}),
   testCase({arguments = $[ 1.0, 2.0 ] expected = 3.0)}),
   testCase({arguments = ( 1.0, 2.0 ) expected = 3.0)}), <- probably better to use tuple
)      
   = x + y;*/

singleton Helper
{
   testMe(int arg1, int arg2)
      = arg1 + arg2;
      
   testMe(int arg1, int arg2, int arg3)
      = arg1 + arg2 + arg3;
}

public Program()
{
   object[] list := $[1, 2, 3];
   
   Console.printLine("The result is ", Helper.testMe(...list));
   
   Console.printLine("The result is ", Helper.testMe(...(1, 2)));
}
