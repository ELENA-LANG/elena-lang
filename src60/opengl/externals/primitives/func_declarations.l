import system'drawing;

public struct WGLGetExtensionsStringARBPTR    : wgl_func<pointer>(HDC dc);

public struct WGLGetProcAddress      : extern_winapi_func<pointer>(string name);
public struct GLGetStringPTR         : extern_winapi_func<pointer>(int name);

use intptr  = UnsafePointer<int>;
use uintptr = UnsafePointer<uint>;
use double  = LongNumber;
use ulong   = LongNumber;
use ubyte   = ByteNumber;

// --- external function wrappers

public struct GLint_int_int_int_int_int_int_int_int_int_int_int_int_int_int : wgl_func(int arg1,int arg2,int arg3,int arg4,int arg5,int arg6,int arg7,int arg8,int arg9,int arg10,int arg11,int arg12,int arg13,int arg14,int arg15);

public struct GLint_int_int_int_int_int_int_int_int_int_int_int   : wgl_func(int arg1,int arg2, int arg3, int arg4, int arg5, int arg6, int arg7, int arg8, int arg9, int arg10, int arg11, int arg12);

public struct GLint_int_int_int_int_int_int_int_int_int_ptr       : wgl_func(int arg1,int arg2,int arg3,int arg4,int arg5,int arg6,int arg7,int arg8,int arg9,int arg10,pointer arg11);

public struct GLint_int_int_int_int_int_int_int_int_int           : wgl_func(int arg1,int arg2,int arg3,int arg4,int arg5,int arg6,int arg7,int arg8,int arg9,int arg10);
public struct GLint_int_int_int_int_int_int_int_int_ptr           : wgl_func(int arg1,int arg2,int arg3,int arg4,int arg5,int arg6,int arg7,int arg8,int arg9,pointer arg10);
public struct GLint_double_double_int_int_double_double_int_int_ptr: wgl_func(int arg1,double arg2,double arg3,int arg4,int arg5,double arg6,double arg7,int arg8,int arg9,pointer arg10);

public struct GLint_int_int_int_int_int_int_int_ptr               : wgl_func(int arg1,int arg2,int arg3,int arg4,int arg5,int arg6,int arg7,int arg8,pointer arg9);
public struct GLint_int_int_int_int_int_int_int_int               : wgl_func(int arg1,int arg2,int arg3,int arg4,int arg5,int arg6,int arg7,int arg8,int arg9);

public struct GLint_int_int_int_int_int_int_int                   : wgl_func(int arg1,int arg2,int arg3,int arg4,int arg5,int arg6,int arg7,int arg8);
public struct GLint_int_int_int_int_int_int_ptr                   : wgl_func(int arg1,int arg2,int arg3,int arg4,int arg5,int arg6,int arg7,pointer arg8);
public struct GLint_int_ptr_ptr_ptr_ptr_ptr_ptr                   : wgl_func(int arg1,int arg2,pointer arg3,pointer arg4,pointer arg5,pointer arg6,pointer arg7,pointer arg8);

public struct GLint_int_ptr_int_int_int_int                       : wgl_func(int arg1,int arg2,pointer arg3,int arg4,int arg5,int arg6,int arg7);
public struct GLint_int_intptr_intptr_int_int_ptr                 : wgl_func(int arg1,int arg2,intptr arg3,intptr arg4,int arg5,int arg6,pointer arg7);
public struct GLint_int_int_ptr_int_int_int                       : wgl_func(int arg1,int arg2,int arg3,pointer arg4,int arg5,int arg6,int arg7);
public struct GLint_int_int_int_int_int_int                       : wgl_func(int arg1,int arg2,int arg3,int arg4,int arg5,int arg6,int arg7);
public struct GLint_int_int_int_int_ptr_int                       : wgl_func(int arg1,int arg2,int arg3,int arg4,int arg5,pointer arg6,int arg7);
public struct GLint_int_int_ptr_ptr_ptr_ptr                       : wgl_func(int arg1,int arg2,int arg3,pointer arg4,pointer arg5,pointer arg6,pointer arg7);
public struct GLint_int_int_int_int_int_ptr                       : wgl_func(int arg1,int arg2,int arg3,int arg4,int arg5,int arg6,pointer arg7);

public struct GLint_int_int_int_int_int                           : wgl_func(int arg1, int arg2, int arg3, int arg4, int arg5, int arg6);
public struct GLint_int_int_int_int_ptr                           : wgl_func(int arg1,int arg2,int arg3,int arg4,int arg5,pointer arg6);
public struct GLint_int_int_int_ptr_int                           : wgl_func(int arg1,int arg2,int arg3,int arg4,pointer arg5,int arg6);
public struct GLint_int_int_ptr_int_int                           : wgl_func(int arg1,int arg2,int arg3,pointer arg4,int arg5,int arg6);
public struct GLint_int_int_int_ptr_ptr                           : wgl_func(int arg1,int arg2,int arg3,int arg4,pointer arg5,pointer arg6);
public struct GLint_ptr_int_ptr_int_ptr                           : wgl_func(int arg1,pointer arg2,int arg3,pointer arg4,int arg5,pointer arg6);
public struct GLdouble_double_double_double_double_double         : wgl_func(double arg1,double arg2,double arg3,double arg4,double arg5,double arg6);
public struct GLint_double_double_int_double_double               : wgl_func(int arg1,double arg2,double arg3,int arg4,double arg5,double arg6);
public struct GLint_double_double_int_int_ptr                     : wgl_func(int arg1,double arg2,double arg3,int arg4,int arg5,pointer arg6);

public struct GLint_int_int_int_int                               : wgl_func(int arg1, int arg2, int arg3, int arg4, int arg5);
public struct GLint_int_int_intptr_intptr                         : wgl_func(int arg1, int arg2, int arg3, intptr arg4, intptr arg5);
public struct GLint_int_int_int_ptr                               : wgl_func(int arg1,int arg2,int arg3,int arg4,pointer arg5);
public struct GLint_int_intptr_intptr_intptr                      : wgl_func(int arg1,int arg2,intptr arg3,intptr arg4,intptr arg5);
public struct Gint_int_int_int_int                                : wgl_func(int arg1,int arg2,int arg3,int arg4,int arg5);
public struct GLint_ptr_int_ptr_int                               : wgl_func(int arg1,pointer arg2,int arg3,pointer arg4,int arg5);
public struct GLint_int_ptr_int_int                               : wgl_func(int arg1,int arg2,pointer arg3,int arg4,int arg5);
public struct GLint_double_double_double_double                   : wgl_func(int arg1,double arg2,double arg3,double arg4,double arg5);
public struct GLptr_int_int_ptr_ptr                               : wgl_func(pointer arg1,int arg2,int arg3,pointer arg4,pointer arg5);
public struct GLint_int_int_ptr_int                               : wgl_func(int arg1,int arg2,int arg3,pointer arg4,int arg5);
public struct GLint_int_int_ptr_ptr                               : wgl_func(int arg1,int arg2,int arg3,pointer arg4,pointer arg5);
public struct GLint_int_ptr_int_ptr                               : wgl_func(int arg1,int arg2,pointer arg3,int arg4,pointer arg5);
public struct GLint_short_short_short_short                       : wgl_func(int arg1,short arg2,short arg3,short arg4,short arg5);
public struct GLint_ubyte_ubyte_ubyte_ubyte                       : wgl_func(int arg1,ubyte arg2,ubyte arg3,ubyte arg4,ubyte arg5);

public struct GLdouble_double_double_double                       : wgl_func(double arg1,double arg2,double arg3,double arg4);
public struct GLint_int_int_int                                   : wgl_func(int arg1,int arg2,int arg3,int arg4);
public struct GLint_int_int_ptr                                   : wgl_func(int arg1, int arg2, int arg3, pointer arg4);
public struct GLint_intptr_intptr_ptr                             : wgl_func(int arg1,intptr arg2,intptr arg3,pointer arg4);
public struct GLint_intptr_ptr_int                                : wgl_func(int arg1,intptr arg2,pointer arg3,int arg4);
public struct GLint_int_ptr_ptr                                   : wgl_func(int arg1,int arg2,pointer arg3,pointer arg4);
public struct GLint_ptr_int_int                                   : wgl_func(int arg1,pointer arg2,int arg3,int arg4);
public struct GLint_double_double_double                          : wgl_func(int arg1,double arg2,double arg3,double arg4);
public struct GLint_int_int_string                                : wgl_func(int arg1,int arg2,int arg3,string arg4);
public struct GLint_int_ptr_int                                   : wgl_func(int arg1,int arg2,pointer arg3,int arg4);
public struct GLint_short_short_short                             : wgl_func(int arg1,short arg2,short arg3,short arg4);
public struct GLint_ptr_ptr_int                                   : wgl_func(int arg1,pointer arg2,pointer arg3,int arg4);
public struct GLshort_short_short_short                           : wgl_func(short arg1,short arg2,short arg3,short arg4);
public struct GLubyte_ubyte_ubyte_ubyte                           : wgl_func(ubyte arg1,ubyte arg2,ubyte arg3,ubyte arg4);
public struct GLushort_ushort_ushort_ushort                       : wgl_func(ushort arg1,ushort arg2,ushort arg3,ushort arg4);
public struct GLbyte_byte_byte_byte                               : wgl_func(byte arg1,byte arg2,byte arg3,byte arg4);
public struct GLfloat_float_float_float                           : wgl_func(float arg1,float arg2,float arg3,float arg4);
public struct ptr__GLint_intptr_intptr_int                        : wgl_func<pointer>(int arg1,intptr arg2,intptr arg3,int arg4);

public struct GLint_int_int                                       : wgl_func(int arg1,int arg2,int arg3);
public struct GLint_int_ptr                                       : wgl_func(int arg1, int arg2, pointer arg3);
public struct GLint_intptr_intptr                                 : wgl_func(int arg1,intptr arg2,intptr arg3);
public struct GLint_double_double                                 : wgl_func(int arg1,double arg2,double arg3);
public struct GLptr_int_long                                      : wgl_func(pointer arg1,int arg2,long arg3);
public struct GLint_int_string                                    : wgl_func(int arg1,int arg2,string arg3);
public struct GLint_short_short                                   : wgl_func(int arg1,short arg2,short arg3);
public struct GLdouble_double_double                              : wgl_func(double arg1,double arg2,double arg3);
public struct GLshort_short_short                                 : wgl_func(short arg1,short arg2,short arg3);
public struct GLushort_ushort_ushort                              : wgl_func(ushort arg1,ushort arg2,ushort arg3);
public struct GLubyte_ubyte_ubyte                                 : wgl_func(ubyte arg1,ubyte arg2,ubyte arg3);
public struct GLbyte_byte_byte                                    : wgl_func(byte arg1,byte arg2,byte arg3);
public struct GLint_ptr_ptr                                       : wgl_func(int arg1,pointer arg2,pointer arg3);
public struct GLint_int_double                                    : wgl_func(int arg1,int arg2,double arg3);
public struct int__GLint_int_string                               : wgl_func<int>(int arg1,int arg2,string arg3);
public struct int__GLptr_int_ulong                                : wgl_func<int>(pointer arg1,int arg2,ulong arg3);
public struct int__int_ptr_ptr                                    : wgl_func<int>(int arg1,pointer arg2,pointer arg3);

public struct GLFUNC_ptr_ptr                                      : wgl_func(pointer arg1, pointer arg2);
public struct GLint_uintptr                                       : wgl_func(int arg1, uintptr arg2);
public struct GLint_ptr                                           : wgl_func(int arg1, pointer arg2);        // !! check if it is used
public struct GLint_int                                           : wgl_func(int arg1,int arg2);
public struct GLptr_ptr                                           : wgl_func(pointer arg1,pointer arg2);
public struct GLint_double                                        : wgl_func(int arg1,double arg2);
public struct GLint_string                                        : wgl_func(int arg1,string arg2);
public struct GLint_short                                         : wgl_func(int arg1,short arg2);
public struct GLshort_short                                       : wgl_func(short arg1,short arg2);
public struct GLdouble_double                                     : wgl_func(double arg1,double arg2);
public struct GLint_ushort                                        : wgl_func(int arg1,ushort arg2);
public struct GLint_intptr                                        : wgl_func(int arg1,intptr arg2);
public struct int__GLint_string                                   : wgl_func<int>(int arg1,string arg2);
public struct int__GLint_int                                      : wgl_func<int>(int arg1, int arg2);
public struct ptr__GLint_int                                      : wgl_func<pointer>(int arg1,int arg2);
public struct ptr__int_int                                        : wgl_func<pointer>(int arg1,int arg2);
public struct int__GLint_ptr                                      : wgl_func<int>(int arg1,pointer arg2);

public struct GLFUNC_intptr                                       : wgl_func(intptr arg1);
public struct GLFUNC_int                                          : wgl_func(int arg1);
public struct GLFUNC_ptr                                          : wgl_func(pointer arg1);
public struct GLFUNC_double                                       : wgl_func(double arg1);
public struct GLFUNC_ubyte                                        : wgl_func(ubyte arg1);
public struct GLFUNC_byte                                         : wgl_func(byte arg1);
public struct GLFUNC_short                                        : wgl_func(short arg1);
public struct GLFUNC_int__int                                     : wgl_func<int>(int arg1);
public struct GLFUNC_int__ptr                                     : wgl_func<int>(pointer arg1);

public struct GLFUNC_VOID                                         : wgl_func();
public struct GLFUNC_int__VOID                                    : wgl_func<int>();
