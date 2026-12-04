import system'text'parsing;
import extensions;
import ltests;

/*MyTest(x,y) : 
   testCase({arguments = $[ 1, 2 ] expected = 3}),
   testCase({arguments = $[ 1.0, 2.0 ] expected = 3.0)}),
   testCase({arguments = ( 1.0, 2.0 ) expected = 3.0)}), <- probably better to use tuple
)      
   = x + y;*/


public Program()
{
   Engine.run();
}
