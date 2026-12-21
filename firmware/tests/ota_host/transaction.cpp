#include "ports.h"
#include "github_ota_http.cpp"
namespace GithubOta {
const char* versionTag(){return "v1.4.2";}
const char* identity(){return "openhop-app:lilygo_t3s3:v1.4.2";}
}
std::string load(const std::string& path){std::ifstream f(path,std::ios::binary);assert(f);return {std::istreambuf_iterator<char>(f),{}};}
bool allowed=true;
int main(int argc,char** argv){
    assert(argc>=2);
    std::string dir=std::string(argv[1])+"/";
    auto app=load(dir+"firmware.bin"), line=load(dir+"ota.txt");
    if(line.back()=='\n')line.pop_back();
    loader=load(dir+"bootloader.bin");table=load(dir+"partitions.bin");
    WebServer w; GithubOta::bind(w,[]{return allowed;});
    w.headers={{"Origin","http://127.0.0.1"},{"Content-Type","multipart/form-data; boundary=example"},
               {"X-OpenHop-Boot",std::string(32,'5')},{"X-OpenHop-Manifest",line}};
    const auto done=[&](){w.routes.at("/api/ota/install")();GithubOta::discardIncomplete();assert(!writing);};
    const auto send=[&](Stage phase){w.data.status=phase;w.body();};
    const auto upload=[&](const std::string& data){
        w.data.totalSize=0;send(UPLOAD_FILE_START);
        for(size_t i=0;i<data.size();i+=sizeof(w.data.buf)){
            size_t n=std::min(sizeof(w.data.buf),data.size()-i);
            memcpy(w.data.buf,data.data()+i,n);w.data.currentSize=n;send(UPLOAD_FILE_WRITE);w.data.totalSize+=n;
        }
        send(UPLOAD_FILE_END);
    };
    if(argc==4){ // browser harness submits exact observed header and request payload
        w.headers["X-OpenHop-Manifest"]=argv[2];
        if(std::string(argv[3])=="check")w.routes.at("/api/ota/check")();
        else {upload(load(argv[3]));done();}
        std::cout<<w.code<<" "<<w.result<<"\n";return w.code==200?0:1;
    }
    allowed=false;w.routes.at("/api/ota")();assert(w.result.empty());allowed=true;
    w.routes.at("/api/ota")();assert(w.code==200 && w.result.size()<2048);
    assert(w.result.find("\"heap_free\":81112")!=std::string::npos);
    assert(w.result.find("\"heap_min\":56320")!=std::string::npos);
    assert(w.result.find("\"heap_largest\":40000")!=std::string::npos);
    w.routes.at("/api/ota/check")();assert(w.result=="verified" && !opens);
    for(auto key:{"Origin","X-OpenHop-Manifest","X-OpenHop-Boot"}){
        auto original=w.headers[key];w.headers[key][original.size()-1]^=1;
        upload(app);done();assert(!opens);w.headers[key]=original;
    }
    allowed=false;upload(app);done();allowed=true;assert(!opens);
    for(auto* part:{&loader,&table}){(*part)[20]^=1;upload(app);done();(*part)[20]^=1;assert(!opens);}
    upload(app.substr(0,app.size()-1));done();assert(w.code==409);
    upload(app+"x");done();assert(w.code==409);
    send(UPLOAD_FILE_START);send(UPLOAD_FILE_ABORTED);GithubOta::discardIncomplete();assert(!writing);
    upload(app);GithubOta::discardIncomplete();assert(!writing);done();assert(w.code==409);
    upload(app);send(UPLOAD_FILE_START);done();assert(w.code==409);
    fault=true;upload(app);done();fault=false;assert(w.code==409);
    upload(app);staged[100]^=1;done();assert(w.code==422);
    assert(activations==0 && !ESP.restarts);
    upload(app);done();assert(w.code==200 && w.result=="rebooting" && staged==app && activations==1 && ESP.restarts==1);
    std::cout<<"Signed application through production callbacks PASS: "<<app.size()<<" bytes, "<<aborts<<" aborts; no invalid activation\n";
}
