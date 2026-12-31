package com.ijue30s.tttrecomp;

final class Data {
    static { System.loadLibrary("ttt"); }
    static native String unpack(int fd, String dir);
    static native long done();
    static native void stop();
}
