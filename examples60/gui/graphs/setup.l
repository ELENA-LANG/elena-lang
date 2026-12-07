import system'dynamic'expressions;
import extensions'scripting;
import logger;

// set up logger
public symbol Initialization = true.then(
   {
      LogSetup
      .registerFromString(__project_constants["logger"])
      .injectErrorHandler()
      .injectLogger();
   });

public SetUp()
{
   XScript.import("Provider", Provider);

   forward ScriptFunction();   
}
