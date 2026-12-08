import extensions;

singleton Context
{
   bool empty()
      = true;

   peek()
   {
      NotSupportedException.raise()
   }
}

public Program()
{
   if(!Context.empty() && Context.peek() == 2) {
      Console.writeLine("Works!")
   }
}
