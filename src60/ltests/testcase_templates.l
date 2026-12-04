import extensions;
import system'text;

// NOTE : actually it must be private, but it is not yet possible
public singleton TestHelper
{
   string formatName(string name, Enumerable args)
      = new StringBuilder().print(name, "(", args, ")").Value;
}

#new __string testCaseCollection;

public inline testCase()
{
   #share super __string testCaseCollection;

   #let testCaseCollection += 
   ::{
      string TestName = $name __decl;

      function()
         => __decl;
   };
}

public inline testCase(args, expectedArg)
{
   #share super __string testCaseCollection;

   #let testCaseCollection += 
   ::{
      string TestName
         = TestHelper.formatName($name __decl, args.asEnumerable());

      function()
      {
         Assert.ifEqual(__decl(...args), expectedArg);
         Console.write(".");
      }
   };
}
