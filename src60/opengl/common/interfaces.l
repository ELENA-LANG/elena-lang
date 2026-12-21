
public interface IGLCanvas
{
   abstract clear(OVec4 color);

   abstract drawTriangles(OVertexArrayObject vao, int offset);
}

public interface IGLVertexArray
{
   get abstract uint Id();

   abstract free();
}
