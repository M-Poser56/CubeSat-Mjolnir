//Data cleaning script for the flight data .csv files
//root macro
//takes in a .csv file, cleans the data and re-outputs the data into an organized root file TTree structure


//data cleaning is needed because there are erroneous temp readings (known to be non-physical), single offset points
//where the temp is jumping from reasonable *C values to -117, and then the next reading is proper again. This could be
//due to sampling timing jitter, but is also likely due to low operational temperature and potential hardware damage
//to the IMU board

//csv data structure is as follows:
//timestamp, pitch ,roll ,yaw ,temp_C ,accel_x_ms2 ,accel_y_ms2 ,accel_z_ms2 ,linaccel_x_ms2 ,linaccel_y_ms2 ,linaccel_z_ms2 ,gravity_x_ms2 ,gravity_y_ms2 ,gravity_z_ms2 ,gyro_x_rads ,gyro_y_rads ,gyro_z_rads ,mag_x_uT ,mag_y_uT ,mag_z_uT ,quat_w ,quat_x ,quat_y ,quat_z ,cal_sys ,cal_gyro ,cal_accel ,cal_mag 

//I am interested in plotting the temp data, as well as the cal values

/*
DATA CLEANING NOTES
Note for developer after the initial Temp correction

There seem to be erroneous readings on some of the plots, which I would like to dig into
If there is a pileup of erroneous readings at a given timestamp, then perhaps it is a 
correlated issue

As well, for the erroneous readings there could potentially be single bit flipping/another cause
for the bad data (ie, the temp corrections were needed due to a bit flip, pattern seen in data)

Marked below are the branches which need to be cleaned, and notes about the data points

pitch-> erroneous point at y=2000, x=6400 (~)
accel_x_ms2-> one at x=4800, y=310, another at x=13100, y=-310
accel_y_ms2-> same deal, x=6000 and x=6700, y=-320
accel_z_ms2-> 3 points, +-2000 at x=3700, 8300, 14000
linaccel_y_ms2-> x=3700, y=325
linaccel_z_ms2-> x=6300, y=325
gravity_x_ms2-> x=5900, y=325
gravity_z_ms2-> x=10,000, y=325
gyro_y_rads-> x=5800, 6200, y=-35
gyro_z_rads-> x=6000, y=35
mag_x_uT-> x=9000, 14000, y=2000
mag_z_uT-> x=3000, 14000, y=2000    x=8200, y=-2000

Should be able to 'clean' these points as TTree manipulations, on the end of the 

As a final note, it looks like the x axis data for most of the measurements is buggered,
which isn't great. Could be a bit flip issue (like temperature), but there seems to be
'banding' which is pretty severe for most of the data taken. May not be rectifiable

*/



#include <TFile.h>
#include <TTree.h>
#include <TDatime.h>
#include <cstdio>
#include <ROOT/RDataFrame.hxx>
#include <ROOT/RCsvDS.hxx>

#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include <iostream>

//A lot of the fancy functions here are made by claude, to perform the initial data migration
//from csv to the FlightData_raw.root file
//Temperature data cleaning written by claude, the remaining single outliers were handled by me
//offers a cleaner version from plotting

// Split a line on a delimiter, trimming whitespace and \r (Windows line endings)
std::vector<std::string> splitLine(const std::string &line, char delim)
{
    std::vector<std::string> tokens;
    std::stringstream ss(line);
    std::string item;
    while (std::getline(ss, item, delim)) {
        const auto first = item.find_first_not_of(" \t\r\"");
        const auto last  = item.find_last_not_of(" \t\r\"");
        tokens.push_back(first == std::string::npos ? "" : item.substr(first, last - first + 1));
    }
    return tokens;
}

// Parse "YYYY-MM-DD HH:MM:SS" (fractional seconds allowed) into Unix time in seconds.
// Returns false if the string doesn't match the format.
bool parseTimestamp(const std::string &s, double &unixTime)
{
    int Y, M, D, h, m;
    double sec;
    if (std::sscanf(s.c_str(), "%d-%d-%d %d:%d:%lf", &Y, &M, &D, &h, &m, &sec) != 6)
        return false;
    TDatime dt(Y, M, D, h, m, (int)sec);              // interpreted as local time
    unixTime = dt.Convert() + (sec - (int)sec);       // keep any sub-second part
    return true;
}

// Strict number parse: fails if anything is left over (stod alone would
// happily turn "2026-11-06 13:36:03" into 2026)
bool parseDouble(const std::string &s, double &out)
{
    try {
        size_t pos = 0;
        out = std::stod(s, &pos);
        return pos == s.size();
    } catch (const std::exception &) {
        return false;
    }
}




//main function to run when loading macro
void csvToTree(const char *inFile   = "data.csv", //this is passed as an argument when calling to be the csv you want
               const char *outFile  = "FlightData_raw.root",
               const char *treeName = "FlightDataTree",
               char delim = ',')
{
    std::ifstream csv(inFile);
    if (!csv.is_open()) {
        std::cerr << "Error: cannot open " << inFile << std::endl;
        return;
    }

    // --- Read header -> branch names
    std::string line;
    if (!std::getline(csv, line)) {
        std::cerr << "Error: " << inFile << " is empty" << std::endl;
        return;
    }
    std::vector<std::string> names = splitLine(line, delim);
    const size_t nCols = names.size();

    // --- Output file and tree
    TFile *fOut = TFile::Open(outFile, "RECREATE");
    if (!fOut || fOut->IsZombie()) {
        std::cerr << "Error: cannot create " << outFile << std::endl;
        return;
    }
    TTree *tree = new TTree(treeName, Form("Tree from %s", inFile));

    // One double per column. Size the vector BEFORE branching so the
    // addresses handed to ROOT never move.
    std::vector<double> values(nCols, 0.0);
    for (size_t i = 0; i < nCols; ++i) {
        tree->Branch(names[i].c_str(), &values[i], (names[i] + "/D").c_str());
    }

    // The "timestamp" column is stored as Unix time (s). An extra branch t_s
    // holds seconds elapsed since the first reading, which is easier to plot.
    int tsCol = -1;
    for (size_t i = 0; i < nCols; ++i)
        if (names[i] == "timestamp") tsCol = (int)i;

    double t_s = 0.0, t0 = -1.0;
    if (tsCol >= 0) tree->Branch("t_s", &t_s, "t_s/D");

    // --- Loop over data rows
    Long64_t nRows = 0, nSkipped = 0, lineNo = 1;
    while (std::getline(csv, line)) {
        ++lineNo;
        if (line.empty() || line[0] == '#') continue;   // skip blanks/comments

        std::vector<std::string> tokens = splitLine(line, delim);
        if (tokens.size() != nCols) {
            std::cerr << "Warning: line " << lineNo << " has " << tokens.size()
                      << " columns, expected " << nCols << " - skipping" << std::endl;
            ++nSkipped;
            continue;
        }

        bool ok = true;
        for (size_t i = 0; i < nCols; ++i) {
            const bool parsed = ((int)i == tsCol) ? parseTimestamp(tokens[i], values[i])
                                                  : parseDouble(tokens[i], values[i]);
            if (!parsed) {
                std::cerr << "Warning: line " << lineNo << ", column '" << names[i]
                          << "': cannot parse '" << tokens[i] << "' - skipping" << std::endl;
                ok = false;
                break;
            }
        }
        if (!ok) { ++nSkipped; continue; }

        if (tsCol >= 0) {
            if (t0 < 0) t0 = values[tsCol];   // first good row sets t = 0
            t_s = values[tsCol] - t0;
        }

        tree->Fill();
        ++nRows;
    }

    // --- Write and close
    fOut->cd();
    tree->Write();
    fOut->Close();   // also deletes the tree, which the file owns

    std::cout << "Wrote " << nRows << " entries (" << nCols << " branches) to "
              << outFile << ":" << treeName;
    if (nSkipped) std::cout << "  [" << nSkipped << " rows skipped]";
    std::cout << std::endl;
    return;
}



//will add TTree manipulation to this, should overwrite the current _cleaned.root file
//(human addition)
//


void dataClean(const char *inFile    = "FlightData_raw.root",
               const char *outFile   = "FlightData_cleaned.root",
               const char *treeName  = "FlightDataTree",
               double      threshold = -60.0)   // readings below this get +128
{
    //loop through newly created root file & TTree structure, clean temperature data branch

    //it seems that upon plotting the raw data, the temperature values are offset by -128
    //this creates an exact "phantom curve" under the actual curve, from an I2C bit-flip
    //(BNO055 clock-stretching issue with the Pi). The temp byte is signed, so a misread
    //top bit turns +13 C into -115 C.
    //thus, to fix this, add 128 to all temp values below -60C (board is not rated below -40C)

    // --- Open the raw file and get the tree
    TFile *fIn = TFile::Open(inFile, "READ");
    if (!fIn || fIn->IsZombie()) {
        std::cerr << "Error: cannot open " << inFile << std::endl;
        return;
    }
    TTree *rawTree = nullptr;
    fIn->GetObject(treeName, rawTree);
    if (!rawTree) {
        std::cerr << "Error: no tree '" << treeName << "' in " << inFile << std::endl;
        fIn->Close();
        return;
    }

    // Point temp_C at a local variable BEFORE cloning, so the clone shares the
    // same address: whatever is in `temp` when we call Fill() is what gets written.
    double temp = 0.0;
    rawTree->SetBranchAddress("temp_C", &temp);
    //branch address declarations for the branches to be corrected
    double pitch = 0.0;
    rawTree->SetBranchAddress("pitch", &pitch);
    double accel_x_ms2 = 0.0;
    rawTree->SetBranchAddress("accel_x_ms2", &accel_x_ms2);
    double accel_y_ms2 = 0.0;
    rawTree->SetBranchAddress("accel_y_ms2", &accel_y_ms2);
    double accel_z_ms2 = 0.0;
    rawTree->SetBranchAddress("accel_z_ms2", &accel_z_ms2);
    double linaccel_y_ms2 = 0.0;
    rawTree->SetBranchAddress("linaccel_y_ms2", &linaccel_y_ms2);
    double linaccel_z_ms2 = 0.0;
    rawTree->SetBranchAddress("linaccel_z_ms2", &linaccel_z_ms2);
    double gravity_x_ms2 = 0.0;
    rawTree->SetBranchAddress("gravity_x_ms2", &gravity_x_ms2);
    double gravity_z_ms2 = 0.0;
    rawTree->SetBranchAddress("gravity_z_ms2", &gravity_z_ms2);
    double gyro_y_rads = 0.0;
    rawTree->SetBranchAddress("gyro_y_rads", &gyro_y_rads);
    double gyro_z_rads = 0.0;
    rawTree->SetBranchAddress("gyro_z_rads", &gyro_z_rads);
    double mag_x_uT = 0.0;
    rawTree->SetBranchAddress("mag_x_uT", &mag_x_uT);
    double mag_z_uT = 0.0;
    rawTree->SetBranchAddress("mag_z_uT", &mag_z_uT);
    

    // --- Output file and an empty copy of the tree (same branches, 0 entries)
    TFile *fOut = TFile::Open(outFile, "RECREATE");
    if (!fOut || fOut->IsZombie()) {
        std::cerr << "Error: cannot create " << outFile << std::endl;
        fIn->Close();
        return;
    }
    TTree *cleanTree = rawTree->CloneTree(0);
    cleanTree->SetTitle(Form("%s (cleaned IMU data points (no outliers))", rawTree->GetTitle()));

    // Extra branch flagging which entries were corrected, so you can still
    // plot / count them later, e.g. Draw("temp_C:t_s/60", "temp_corrected")
    bool corrected = false;
    cleanTree->Branch("temp_corrected", &corrected, "temp_corrected/O");

    // --- Copy entry by entry, fixing temp_C on the way
    const Long64_t nEntries = rawTree->GetEntries();
    Long64_t nCorrected = 0;

    //averaging variables, for later use
    double tempLower;
    double tempUpper;
    for (Long64_t i = 0; i < nEntries; ++i) {
        rawTree->GetEntry(i);          // fills temp (and every other branch)
        //branch cleaning here, before the Fill(); function
        //need to compare the bounds for each entry, if
        //outside window then perform averaging

        //pitch
        if (pitch>1900){ //singular recorded error bound
            TBranch *b = rawTree->GetBranch("pitch");
            //pre&postbuffer load
            b->GetEntry(i-1);
            tempLower = pitch;
            b->GetEntry(i+1);
            tempUpper = pitch;
            //average, written into new tree with Fill();
            pitch = (tempUpper + tempLower)/2;
            std::cout << "pitch fix at entry " << i << ", t_s time (rough): " << i*3.00 <<  " -> " << pitch << std::endl;
        }

        //accel_x_ms2
        if (accel_x_ms2>300||accel_x_ms2<-300){
            TBranch *b = rawTree->GetBranch("accel_x_ms2");            
            b->GetEntry(i-1);
            tempLower = accel_x_ms2;
            b->GetEntry(i+1);
            tempUpper = accel_x_ms2;
            accel_x_ms2 = (tempUpper + tempLower)/2;
            std::cout << "accel_x_ms2 fix at entry " << i << ", t_s time (rough): " << i*3.00 <<  " -> " << accel_x_ms2 << std::endl;
        }

        //accel_y_ms2
        if (accel_y_ms2<-300){
            TBranch *b = rawTree->GetBranch("accel_y_ms2");            
            b->GetEntry(i-1);
            tempLower = accel_y_ms2;
            b->GetEntry(i+1);
            tempUpper = accel_y_ms2;
            accel_y_ms2 = (tempUpper + tempLower)/2;
            std::cout << "accel_y_ms2 fix at entry " << i << ", t_s time (rough): " << i*3.00 <<  " -> " << accel_y_ms2 << std::endl;
        }

        //accel_z_ms2
        if (accel_z_ms2>1900||accel_z_ms2<-1900){
            TBranch *b = rawTree->GetBranch("accel_z_ms2");            
            b->GetEntry(i-1);
            tempLower = accel_z_ms2;
            b->GetEntry(i+1);
            tempUpper = accel_z_ms2;
            accel_z_ms2 = (tempUpper + tempLower)/2;
            std::cout << "accel_z_ms2 fix at entry " << i << ", t_s time (rough): " << i*3.00 <<  " -> " << accel_z_ms2 << std::endl;
        }

        //linaccel_y_ms2
        if (linaccel_y_ms2>300){
            TBranch *b = rawTree->GetBranch("linaccel_y_ms2");            
            b->GetEntry(i-1);
            tempLower = linaccel_y_ms2;
            b->GetEntry(i+1);
            tempUpper = linaccel_y_ms2;
            linaccel_y_ms2 = (tempUpper + tempLower)/2;
            std::cout << "linaccel_y_ms2 fix at entry " << i << ", t_s time (rough): " << i*3.00 <<  " -> " << linaccel_y_ms2 << std::endl;
        }

        //linaccel_z_ms2
        if (linaccel_z_ms2>300){
            TBranch *b = rawTree->GetBranch("linaccel_z_ms2");            
            b->GetEntry(i-1);
            tempLower = linaccel_z_ms2;
            b->GetEntry(i+1);
            tempUpper = linaccel_z_ms2;
            linaccel_z_ms2 = (tempUpper + tempLower)/2;
            std::cout << "linaccel_z_ms2 fix at entry " << i << ", t_s time (rough): " << i*3.00 <<  " -> " << linaccel_z_ms2 << std::endl;
        }

        //gravity_x_ms2
        if (gravity_x_ms2>300){
            TBranch *b = rawTree->GetBranch("gravity_x_ms2");            
            b->GetEntry(i-1);
            tempLower = gravity_x_ms2;
            b->GetEntry(i+1);
            tempUpper = gravity_x_ms2;
            gravity_x_ms2 = (tempUpper + tempLower)/2;
            std::cout << "gravity_x_ms2 fix at entry " << i << ", t_s time (rough): " << i*3.00 <<  " -> " << gravity_x_ms2 << std::endl;
        }

        //gravity_z_ms2
        if (gravity_z_ms2>300){
            TBranch *b = rawTree->GetBranch("gravity_z_ms2");            
            b->GetEntry(i-1);
            tempLower = gravity_z_ms2;
            b->GetEntry(i+1);
            tempUpper = gravity_z_ms2;
            gravity_z_ms2 = (tempUpper + tempLower)/2;
            std::cout << "gravity_z_ms2 fix at entry " << i << ", t_s time (rough): " << i*3.00 <<  " -> " << gravity_z_ms2 << std::endl;
        }

        //gyro_y_rads
        if (gyro_y_rads<-30){
            TBranch *b = rawTree->GetBranch("gyro_y_rads");            
            b->GetEntry(i-1);
            tempLower = gyro_y_rads;
            b->GetEntry(i+1);
            tempUpper = gyro_y_rads;
            gyro_y_rads = (tempUpper + tempLower)/2;
            std::cout << "gyro_y_rads fix at entry " << i << ", t_s time (rough): " << i*3.00 <<  " -> " << gyro_y_rads << std::endl;
        }

        //gyro_z_rads
        if (gyro_z_rads>30){
            TBranch *b = rawTree->GetBranch("gyro_z_rads");            
            b->GetEntry(i-1);
            tempLower = gyro_z_rads;
            b->GetEntry(i+1);
            tempUpper = gyro_z_rads;
            gyro_z_rads = (tempUpper + tempLower)/2;
            std::cout << "gyro_z_rads fix at entry " << i << ", t_s time (rough): " << i*3.00 <<  " -> " << gyro_z_rads << std::endl;
        }

        //mag_x_uT
        if (mag_x_uT>1900){
            TBranch *b = rawTree->GetBranch("mag_x_uT");            
            b->GetEntry(i-1);
            tempLower = mag_x_uT;
            b->GetEntry(i+1);
            tempUpper = mag_x_uT;
            mag_x_uT = (tempUpper + tempLower)/2;
            std::cout << "mag_x_uT fix at entry " << i << ", t_s time (rough): " << i*3.00 <<  " -> " << mag_x_uT << std::endl;
        }

        //mag_z_uT
        if (mag_z_uT>1900||mag_z_uT<-1900){
            TBranch *b = rawTree->GetBranch("mag_z_uT");            
            b->GetEntry(i-1);
            tempLower = mag_z_uT;
            b->GetEntry(i+1);
            tempUpper = mag_z_uT;
            mag_z_uT = (tempUpper + tempLower)/2;
            std::cout << "mag_z_uT fix at entry " << i << ", t_s time (rough): " << i*3.00 <<  " -> " << mag_z_uT << std::endl;
        }



        corrected = (temp < threshold);
        if (corrected) {
            temp += 128.0;
            ++nCorrected;
        }
        cleanTree->Fill();             // writes the corrected temp
    }

    // --- Write and close
    fOut->cd();
    cleanTree->Write();
    fOut->Close();
    fIn->Close();

    std::cout << "dataClean: corrected " << nCorrected << " of " << nEntries
              << " temp_C readings (< " << threshold << " C, +128). Wrote "
              << outFile << ":" << treeName << std::endl;
    return;
}


//plot settings function! (for easy usage)
void plotSettings(){
    FlightDataTree->SetMarkerColor(kBlue-7);
    FlightDataTree->SetMarkerStyle(20);
    FlightDataTree->SetMarkerSize(0.5);
    return;
}