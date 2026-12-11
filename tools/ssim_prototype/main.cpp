// Standalone experiment: Qt image data passed to two SSIM libraries.
#include <QImage>
#include <opencv2/core.hpp>
#include <opencv2/quality/qualityssim.hpp>
#include <rmgr/ssim.h>
#include <sys/resource.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

int main(int argc, char **argv)
{
    if (argc != 5) { std::fprintf(stderr, "usage: ssim_prototype IMAGE SIZE opencv|rmgr|compare noise|identical|shift\n"); return 1; }
    const int n = std::atoi(argv[2]);
    const std::string mode(argv[3]), distortion(argv[4]);
    if (n < 16 || (mode != "opencv" && mode != "rmgr" && mode != "compare") || (distortion != "noise" && distortion != "identical" && distortion != "shift")) return 1;
    QImage input(argv[1]);
    if (input.isNull()) { std::fprintf(stderr, "image load failed\n"); return 1; }
    QImage a = input.convertToFormat(QImage::Format_Grayscale8).scaled(n, n, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    input = QImage();
    QImage b = a.copy();
    unsigned int random = 1234567;
    for (int y=0; y<n; ++y) for (int x=0; x<n; ++x) {
        random = 1664525u*random+1013904223u;
        int v = a.constScanLine(y)[distortion == "shift" ? std::max(0,x-1) : x];
        if (distortion == "noise") v += int((random >> 24) % 21) - 10;
        b.scanLine(y)[x] = static_cast<unsigned char>(std::clamp(v, 0, 255));
    }
    cv::setNumThreads(1);
    cv::Mat ca(n,n,CV_8UC1,const_cast<uchar*>(a.constBits()),a.bytesPerLine());
    cv::Mat cb(n,n,CV_8UC1,const_cast<uchar*>(b.constBits()),b.bytesPerLine());
    std::vector<float> rm(mode == "opencv" ? 0 : n*size_t(n));
    cv::Mat cm;
    auto opencv = [&]() { return cv::quality::QualitySSIM::compute(ca,cb,cm)[0]; };
    auto rmgr = [&]() {
        rmgr::ssim::GeneralParams p{};
        p.width=n; p.height=n; p.imgA.init_interleaved(a.constBits(),a.bytesPerLine(),1,0); p.imgB.init_interleaved(b.constBits(),b.bytesPerLine(),1,0);
        p.ssimMap=rm.data(); p.ssimStep=1; p.ssimStride=n;
        float value=0; int error=rmgr::ssim::compute_ssim(&value,p,nullptr);
        if (error) { std::fprintf(stderr,"rmgr error %d\n",error); std::exit(2); } return double(value);
    };
    auto time = [&](auto fn) { auto start=std::chrono::steady_clock::now(); double result=fn(); double sec=std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count(); std::printf(" score=%.9f seconds=%.6f",result,sec); };
    std::printf("mode=%s distortion=%s size=%d",argv[3],argv[4],n);
    if (mode == "opencv") time(opencv);
    if (mode == "rmgr") time(rmgr);
    if (mode == "compare") {
        time(opencv); time(rmgr);
        for (int margin: {0, 5}) {
            double sum=0, maxdiff=0; size_t count=0;
            for(int y=margin;y<n-margin;y++) for(int x=margin;x<n-margin;x++) { double d=std::abs(double(cm.at<float>(y,x))-rm[size_t(y)*n+x]); sum+=d; maxdiff=std::max(maxdiff,d); ++count; }
            std::printf(" margin%d_mae=%.9g margin%d_max=%.9g",margin,sum/count,margin,maxdiff);
        }
    }
    rusage usage{}; getrusage(RUSAGE_SELF,&usage);
#ifdef __APPLE__
    std::printf(" peak_mib=%.2f\n",usage.ru_maxrss/1048576.0);
#else
    std::printf(" peak_mib=%.2f\n",usage.ru_maxrss/1024.0);
#endif
}
