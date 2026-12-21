using System;
using System.Drawing;
using System.Runtime.InteropServices;

namespace Pulse {
// Render only to our own WS_CHILD. WPF supplies premultiplied BGRA pixels.
internal sealed class InlineSurface : IDisposable {
    [DllImport("d3d11.dll",ExactSpelling=true)]
    static extern int D3D11CreateDevice(IntPtr adapter,int driver,IntPtr software,int flags,
        IntPtr levels,int count,int sdk,out IntPtr device,out int level,out IntPtr context);
    [DllImport("dcomp.dll",ExactSpelling=true)]
    static extern int DCompositionCreateDevice(IntPtr dxgi,ref Guid iid,out IntPtr device);
    [StructLayout(LayoutKind.Sequential)]
    struct Box {internal int Left,Top,Front,Right,Bottom,Back;}
    delegate int Target(IntPtr self,IntPtr hwnd,int top,out IntPtr target);
    delegate int Visual(IntPtr self,out IntPtr visual);
    delegate int Surface(IntPtr self,int width,int height,int format,int alpha,out IntPtr surface);
    delegate int Link(IntPtr self,IntPtr obj);
    delegate int Call(IntPtr self);
    delegate int Begin(IntPtr self,IntPtr rect,ref Guid iid,out IntPtr data,out Point origin);
    delegate void Upload(IntPtr self,IntPtr texture,int index,ref Box box,[In]byte[] bytes,int stride,int depth);
    // COM interface slots from dcomp.h and d3d11.h, including IUnknown.
    static T Method<T>(IntPtr instance,int slot) where T:class{
        var entry=Marshal.ReadIntPtr(Marshal.ReadIntPtr(instance),slot*IntPtr.Size);
        return (T)(object)Marshal.GetDelegateForFunctionPointer(entry,typeof(T));
    }
    static void Check(int hr){if(hr<0)throw new COMException("DirectComposition failed",hr);}
    static void Release(ref IntPtr p){if(p!=IntPtr.Zero){Marshal.Release(p);p=IntPtr.Zero;}}
    static IntPtr Query(IntPtr p,string iid){
        var id=new Guid(iid);IntPtr q;
        Check(Marshal.QueryInterface(p,ref id,out q));return q;
    }
    readonly IntPtr child;
    IntPtr gpu,context,device,target,visual,surface;
    const int Hardware=1,Warp=5,BgraSupport=0x20;
    bool hardware;
    int width,height;
    internal InlineSurface(IntPtr child){this.child=child;}
    void Initialize(){
        var iid=new Guid("c37ea93a-e7aa-450d-b16f-9746cb0407f3");
        IntPtr dxgi=IntPtr.Zero;
        try{
            int feature;
            // The strip is a small, already rasterized BGRA bitmap. WARP
            // avoids a dedicated hardware driver context for these uploads.
            Check(D3D11CreateDevice(IntPtr.Zero,hardware?Hardware:Warp,IntPtr.Zero,BgraSupport,
                IntPtr.Zero,0,7,out gpu,out feature,out context));
            dxgi=Query(gpu,"54ec77fa-1377-44e6-8c32-88fd5f44c84c");
            Check(DCompositionCreateDevice(dxgi,ref iid,out device));
            Check(Method<Target>(device,6)(device,child,1,out target));
            Check(Method<Visual>(device,7)(device,out visual));
            Check(Method<Link>(target,3)(target,visual)); // SetRoot
        }finally{Release(ref dxgi);}
    }
    internal void Draw(Size size,byte[] pixels){
        if(pixels.Length!=checked(size.Width*size.Height*4))throw new ArgumentException("Invalid image size");
#if WINDOW_TEST
        // Never submit visible pixels from an automated positioning test.
        if(Array.Exists(pixels,x=>x!=0))throw new InvalidOperationException("test frame is not transparent");
#endif
        try{UploadFrame(size,pixels);}
        catch(COMException){
            if(hardware)throw;
            // Release the old target before binding the same HWND again.
            // This covers device creation, first upload and later commits.
            ReleaseResources();hardware=true;
            UploadFrame(size,pixels);
        }
    }
    void UploadFrame(Size size,byte[] pixels){
        if(device==IntPtr.Zero)Initialize();
        if(surface==IntPtr.Zero||width!=size.Width||height!=size.Height){
            Release(ref surface);
            width=size.Width;height=size.Height;
            Check(Method<Surface>(device,8)(device,width,height,87,1,out surface));
            Check(Method<Link>(visual,15)(visual,surface)); // SetContent
        }
        var iid=new Guid("cafcb56c-6ac3-4889-bf47-9e23bbd260ec");
        IntPtr data=IntPtr.Zero,texture=IntPtr.Zero;Point offset;
        Check(Method<Begin>(surface,3)(surface,IntPtr.Zero,ref iid,out data,out offset));
        try{
            texture=Query(data,"6f15aaf2-d208-4e89-9ab4-489535d34f9c");
            var rect=new Box{Left=offset.X,Top=offset.Y,Right=offset.X+width,Bottom=offset.Y+height,Back=1};
            Method<Upload>(context,48)(context,texture,0,ref rect,pixels,width*4,0); // UpdateSubresource
        }finally{
            Release(ref texture);Release(ref data);
            Check(Method<Call>(surface,4)(surface)); // EndDraw
        }
        Check(Method<Call>(device,3)(device)); // Commit
    }
    void ReleaseResources(){
        Release(ref surface);Release(ref visual);Release(ref target);Release(ref device);
        Release(ref context);Release(ref gpu);
    }
    public void Dispose(){ReleaseResources();}
}
}
