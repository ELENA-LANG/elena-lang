// --- OVec4 ---

public const struct OVec4
{
   float x : rprop(_x);
   float y : rprop(_y);
   float z : rprop(_z);
   float w : rprop(_w);
   
   constructor(float x, float y, float z, float w)
   {
      _x := x;
      _y := y;
      _z := z;
      _w := w;
   }
   constructor()
   {
      
   }   
}

// --- OVertexBufferData ---

public const struct OVertexBufferData
{
   pointer VerticesList : rprop(verticesList);
   int    VertexSize    : rprop(vertexSize);
   int    ListSize      : rprop(listSize);

   constructor new(const float[] list, int size)
   {
      verticesList := list;
      vertexSize := (:sizeof float) * size;
      listSize := size;
   }
}

// --- OVertexArrayObject ---

public const class OVertexArrayObject
{
   IGLVertexArray       VertexArray       : rprop(vertexArray);
   OVertexBufferData    VertexBufferData  : rprop(vertexBufferData);

   int VertexBufferSize
      = VertexBufferData.ListSize;

   constructor new(IGLVertexArray array, OVertexBufferData data)
   {
      vertexArray := array;
      vertexBufferData := data
   }

   free()
   {
      vertexArray.free();
   }
}
