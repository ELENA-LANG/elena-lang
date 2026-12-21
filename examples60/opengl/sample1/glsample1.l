import xforms;
import forms;
import opengl;
import opengl'common;
import logger;

public symbol Initialization =
   LogSetup
      .registerFromString(__project_constants["logger"])
      .injectErrorHandler()
      .injectLogger();

public class Game
{
   OpenGLEngine Engine:rprop(_engine);

   OpenGLDisplay _display;

   OVertexArrayObject triangleVAO;

   constructor(OGLContext paintContext)
   {
      _engine := OpenGLEngine.new($());
      
      _display := OpenGLDisplay.new(paintContext, _engine);
      
      paintContext.Controller := _display;
   }

   onInit()
   {
      const float[] triangleVertices := $[
         -0.5f, -0.5f, 0.0f,
         0.5f,-0.5f,0.0f,
         0.0f,0.5f,0.0f
      ];

      triangleVAO := _engine.createVertexArrayObject(OVertexBufferData.new(triangleVertices, 3));
   }
      
   onUpdate()
   {
      _engine.Canvas
         .clear($(1.0f, 0.0f, 0.0f, 1.0f))
         .drawTriangles(triangleVAO, 0);
      
      _display.present(false);
   }
}

public class MainWindow : XForm, using(MainWindow)
{
   Game          _game;
   OpenGLDisplay _display;
   
   constructor new()
      <= super new()
   {
      _game := $(glContext);
      
      self.onOpen := (self){
         _game.onInit();

         forward Program.OnUpdate := (){ _game.onUpdate() }
      };
   }

   private onExit(sender)
   {
      forward Program.stop()
   }
}
