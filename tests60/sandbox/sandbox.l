import extensions;

singleton Helper
{
   test(UnsafePointer<uint> pn)
   {
      uint r := *pn;
   }
}

public Program()
{
   uint n := 3;

   Helper.test(&n);
}
