# -*- cmake -*-

project(viewer)

include(00-Common)
# DON'T move Linking.cmake to its place in the alphabetized list below: it
# sets variables on which the 3p .cmake files depend.
include(Linking)

include(Boost)
include(bugsplat)
include(BuildPackagesInfo)
include(BuildVersion)
include(CMakeCopyIfDifferent)
include(CubemapToEquirectangularJS)
include(GLIB)
include(DragDrop)
if (USE_DISCORD)
  include(Discord)
endif ()
include(EXPAT)
include(FMODSTUDIO)
include(GLOD) # <FS:Beq/> restore GLOD
include(Hunspell)
include(JPEGEncoderBasic)
include(LLAppearance)
include(LLAudio)
include(LLCA)
include(LLCommon)
include(LLCoreHttp)
include(LLImage)
include(LLKDU)
include(LLPhysicsExtensions)
include(LLPrimitive)
include(LLWindow)
include(NDOF)
include(NVAPI)
include(OPENAL)
include(OpenGL)
include(OpenSSL)
include(OpenXR)
include(PNG)
include(TemplateCheck)
include(TinyEXR)
include(ThreeJS)
include(Tracy)
include(UI)
include(Velopack)
include(ViewerMiscLibs)
#include(ViewerManager) # <FS:Ansariel> Remove VMP
include(VisualLeakDetector)
include(VulkanGltf)
include(ShaderCheck)   # <WolfViewer 2026-11-08> every shader program variant compiled before the viewer builds
include(VulkanShaders)   # [VULKAN BACKEND 2026-11-08] the same variants as Vulkan SPIR-V for the Vulkan renderer
include(ZLIBNG)
include(LLPrimitive)
include(Growl)
include(ColladaDom)
include(jemalloc)
include(Discord)

if (HAVOK)
   # When using HAVOK_TPV, the library is precompiled, so no need for this

   # Stub and probably havok lib itself is a hack, autobuild loads a 3p that really is a source tarball
   # which includes a CMakeList.txt and then this whole source tree gets pushed into out build ... :/
   # To make matters worse there is a internal assumption about the structure of the viewers CMake layout,
   # which means we need to duct tape this togther ...

   add_subdirectory(${LLPHYSICSEXTENSIONS_SRC_DIR} llphysicsextensions)
   if (NOT "${LLPHYSICSEXTENSIONS_STUB_DIR}" STREQUAL "")
      # for darwin universal builds we need both real llphysicsextensions and the stub for aarch64 fallback
      # this will only be set when HAVOK is ON, otherwise the normal stub fallback will be in effect
      add_subdirectory(${LLPHYSICSEXTENSIONS_STUB_DIR} llphysicsextensionsstub)
   endif()

   # Another hack that works with newer cmake versions:
   cmake_policy( SET CMP0079 NEW)
   if( TARGET llphysicsextensionsstub )
      target_link_libraries(llphysicsextensionsstub llcommon llmath)
   endif()
   if( TARGET llphysicsextensions )
      target_link_libraries(llphysicsextensions llrender )
      if (DARWIN)
        target_compile_options( llphysicsextensions  PRIVATE -Wno-unused-local-typedef)
      endif (DARWIN)
   endif()
endif ()

set(viewer_SOURCE_FILES
# <Add FS includes below this line>
    alfloaterregiontracker.cpp
    animationexplorer.cpp
    ao.cpp
    aoengine.cpp
    aoset.cpp
    chatbar_as_cmdline.cpp
    daeexport.cpp
    dialogstack.cpp
    exoflickr.cpp
    exoflickrauth.cpp
    fsprimfeedauth.cpp
    exogroupmutelist.cpp
    floatermedialists.cpp
    fsareasearch.cpp
    fsareasearchmenu.cpp
    fsassetblacklist.cpp
    fsavatarrenderpersistence.cpp
    fsavatarsearchmenu.cpp
    fsblocklistmenu.cpp
    fschathistory.cpp
    fschatoptionsmenu.cpp
    fscommon.cpp
    fsconsoleutils.cpp
    fscontactsfriendsmenu.cpp
    fsdata.cpp
    fsdroptarget.cpp
    fsexportperms.cpp
    fsfloateraddtocontactset.cpp
    fsfavoritegroups.cpp
    fsinventorycustomtabs.cpp
    fsfloaterassetblacklist.cpp
    fsfloateravataralign.cpp
    fsfloateravatarrendersettings.cpp
    fsfloaterbigpreview.cpp
    fsfloaterblocklist.cpp
    fsfloatercontacts.cpp
    fsfloatercontactsetconfiguration.cpp
    fsfloaterexport.cpp
    fsfloatergroup.cpp
    fsfloatergrouptitles.cpp
    fsgrouptitleregionmgr.cpp
    fsfloaterimport.cpp
    fsfloaterim.cpp
    fsfloaterimcontainer.cpp
    fsfloaternearbychat.cpp
    fsfloaterpartialinventory.cpp
    fsfloaterplacedetails.cpp
    fsfloaterposer.cpp
    fsfloaterposestand.cpp
    fsfloaterprotectedfolders.cpp
    fsfloaterradar.cpp
    fsfloatersearch.cpp
    fsfloatersplashscreensettings.cpp
    fsfloaterstatistics.cpp
    fsfloaterstreamtitle.cpp
    fsfloaterteleporthistory.cpp
    fsfloatervoicecontrols.cpp
    fsfloatervolumecontrols.cpp
    fsfloatervramusage.cpp
    fsfloaterwearablefavorites.cpp
    fsfloaterwhitelisthelper.cpp
    fsjointpose.cpp
    fskeywords.cpp
    fslslbridge.cpp
    fslslbridgerequest.cpp
    fslslpreproc.cpp
    fslslpreprocviewer.cpp
    fsmaniprotatejoint.cpp
    fsmaniptranslatejoint.cpp
    fsmoneytracker.cpp
    fsnamelistavatarmenu.cpp
    fsnearbychatbarlistener.cpp
    fsnearbychatcontrol.cpp
    fsnearbychathub.cpp
    fsnearbychatvoicemonitor.cpp
    fsnewitemctrl.cpp
    fspanelblocklist.cpp
    fspanelcontactsets.cpp
    fspanelface.cpp
    fspanelimcontrolpanel.cpp
    fspanellogin.cpp
    fspanelpreferenceuisounds.cpp
    fspanelprefs.cpp
    fspanelradar.cpp
    fsparticipantlist.cpp
    fspose.cpp
    fsposeranimator.cpp
    fsposestate.cpp
    fsposingmotion.cpp
    fsprimfeedauth.cpp
    fsradar.cpp
    fsradarentry.cpp
    fsradarlistctrl.cpp
    fsradarmenu.cpp
    fsregioncross.cpp
    fsscriptlibrary.cpp
    fsscrolllistctrl.cpp
    fsslurlcommand.cpp
    fstransporterfx.cpp
    fsvirtualtrackpad.cpp
    fswolfwater.cpp
    fsworldmapmessage.cpp
    lggbeamcolormapfloater.cpp
    lggbeammapfloater.cpp
    lggbeammaps.cpp
    lggbeamscolors.cpp
    lggcontactsets.cpp
    lfsimfeaturehandler.cpp
    llflickrconnect.cpp
    llfloaterflickr.cpp
    omnifilter.cpp
    omnifilterengine.cpp
    fsprimfeedconnect.cpp
    fsfloaterprimfeed.cpp
    llpanelopenregionsettings.cpp
    # <FS:Ansariel> [Legacy Bake]
    llagentwearablesfetch.cpp
    vjlocalmesh.cpp
    vjfloaterlocalmesh.cpp
    fslocalmeshimportbase.cpp
    vjlocalmeshimportdae.cpp
    fslocalmeshimportgltf.cpp

    gltfscenemanager.cpp
    # <FS:Ansariel> Group GLTF files into their subfolders
    #gltf/asset.cpp
    #gltf/accessor.cpp
    #gltf/primitive.cpp
    #gltf/animation.cpp
    #gltf/llgltfloader.cpp
    # </FS:Ansariel> Group GLTF files into their subfolders
    groupchatlistener.cpp
    llaccountingcostmanager.cpp
    llaisapi.cpp
    llagent.cpp
    llagentaccess.cpp
    llagentbenefits.cpp
    llagentcamera.cpp
    llagentdata.cpp
    llagentlanguage.cpp
    llagentlistener.cpp
    llagentpicksinfo.cpp
    llagentpilot.cpp
    llagentui.cpp
    llagentwearables.cpp
    llanimstatelabels.cpp
    llappcorehttp.cpp
    llappearancelistener.cpp
    llappearancemgr.cpp
    llappviewer.cpp
    llappviewerlistener.cpp
    llattachmentsmgr.cpp
    llaudiosourcevo.cpp
    llautoreplace.cpp
    llavataractions.cpp
    llavatariconctrl.cpp
    llavatarlist.cpp
    llavatarlistitem.cpp
    llavatarrenderinfoaccountant.cpp
    llavatarrendernotifier.cpp
    llavatarpropertiesprocessor.cpp
    llblockedlistitem.cpp
    llblocklist.cpp
    llbox.cpp
    llbrowsernotification.cpp
    llbuycurrencyhtml.cpp
    llcallingcard.cpp
    llchannelmanager.cpp
    llchatbar.cpp
    llchathistory.cpp
    llchatitemscontainerctrl.cpp
    llchatmsgbox.cpp
    llchiclet.cpp
    llchicletbar.cpp
    llclassifiedinfo.cpp
    llcofwearables.cpp
    llcolorswatch.cpp
    llcommanddispatcherlistener.cpp
    llcommandhandler.cpp
    llcommandlineparser.cpp
    llcommunicationchannel.cpp
    llcompilequeue.cpp
    llconfirmationmanager.cpp
    llcontrolavatar.cpp
    llconversationlog.cpp
    llconversationloglist.cpp
    llconversationloglistitem.cpp
    llconversationmodel.cpp
    llconversationview.cpp
    llcurrencyuimanager.cpp
    llcylinder.cpp
    lldateutil.cpp
    lldebugmessagebox.cpp
    lldebugview.cpp
    lldeferredsounds.cpp
    lldelayedgestureerror.cpp
    lldirpicker.cpp
    lldonotdisturbnotificationstorage.cpp
    lldndbutton.cpp
    lldrawable.cpp
    lldrawpool.cpp
    lldrawpoolalpha.cpp
    lldrawpoolavatar.cpp
    lldrawpoolbump.cpp
    lldrawpoolmaterials.cpp
    lldrawpoolpbropaque.cpp
    lldrawpoolsimple.cpp
    lldrawpoolsky.cpp
    lldrawpoolterrain.cpp
    lldrawpooltree.cpp
    lldrawpoolwater.cpp
    lldrawpoolwlsky.cpp
    lldrawpoolwaterexclusion.cpp
    lldynamictexture.cpp
    llemote.cpp
    llenvironment.cpp
    llestateinfomodel.cpp
    lleventnotifier.cpp
    lleventpoll.cpp
    llexpandabletextbox.cpp
    llexperiencelog.cpp
    llexternaleditor.cpp
    llface.cpp
    llfasttimerview.cpp
    llfavoritesbar.cpp
    llfeaturemanager.cpp
    llfetchedgltfmaterial.cpp
    llfilepicker.cpp
    llfilteredwearablelist.cpp
    llfirstuse.cpp
    llflexibleobject.cpp
    llfloater360capture.cpp
    llfloaterabout.cpp
    llfloateravatarwelcomepack.cpp
    llfloaterbvhpreview.cpp
    llfloateraddpaymentmethod.cpp
    llfloaterauction.cpp
    llfloaterautoreplacesettings.cpp
    llfloateravatarpicker.cpp
    llfloateravatarrendersettings.cpp
    llfloateravatartextures.cpp
    llfloaterbanduration.cpp
    llfloaterbeacons.cpp
    llfloaterbuildoptions.cpp
    llfloaterbulkpermission.cpp
    llfloaterbulkupload.cpp
    llfloaterbump.cpp
    llfloaterbuy.cpp
    llfloaterbuycontents.cpp
    llfloaterbuycurrency.cpp
    llfloaterbuycurrencyhtml.cpp
    llfloaterbuyland.cpp
    llfloatercamera.cpp
    llfloatercamerapresets.cpp
    llfloaterchangeitemthumbnail.cpp
    llfloaterchatmentionpicker.cpp
    llfloaterchatvoicevolume.cpp
    llfloaterclassified.cpp
    llfloatercolorpicker.cpp
    llfloaterconversationlog.cpp
    llfloaterconversationpreview.cpp
    llfloatercreatelandmark.cpp
    llfloaterdeleteprefpreset.cpp
    llfloaterdestinations.cpp
    llfloaterdirectory.cpp
    llfloaterdisplayname.cpp
    llfloatereditenvironmentbase.cpp
    llfloatereditextdaycycle.cpp
    llfloateremojipicker.cpp
    llfloaterenvironmentadjust.cpp
    llfloaterevent.cpp
    llfloaterexperiencepicker.cpp
    llfloaterexperienceprofile.cpp
    llfloaterexperiences.cpp
    llfloaterfixedenvironment.cpp
    llfloaterfonttest.cpp
    llfloaterforgetuser.cpp
    llfloatergesture.cpp
    llfloatergltfasseteditor.cpp
    llfloatergodtools.cpp
    llfloatergotoline.cpp
    llfloatergridstatus.cpp
    llfloatergroupbulkban.cpp
    llfloatergroupinvite.cpp
    llfloatergroups.cpp
    llfloaterhandler.cpp
    llfloaterhelpbrowser.cpp
    llfloaterhoverheight.cpp
    llfloaterhowto.cpp
    llfloaterhud.cpp
    llfloaterimagepreview.cpp
    llfloaterimsessiontab.cpp
    llfloaterimsession.cpp
    llfloaterimcontainer.cpp
    llfloaterinspect.cpp
    llfloaterinventorysettings.cpp
    llfloaterinventorythumbnailshelper.cpp
    llfloaterjoystick.cpp
    llfloaterlagmeter.cpp
    llfloaterland.cpp
    llfloaterlandholdings.cpp
    llfloaterlinkreplace.cpp
    llfloaterloadprefpreset.cpp
    llfloatermarketplacelistings.cpp
    llfloatermap.cpp
    llfloatermediasettings.cpp
    llfloatermemleak.cpp
    llfloatermodelpreview.cpp
    llfloatermodeluploadbase.cpp
    llfloatermyscripts.cpp
    llfloatermyenvironment.cpp
    llfloaternamedesc.cpp
    llfloaternewfeaturenotification.cpp
    llfloaternotificationsconsole.cpp
    llfloaternotificationstabbed.cpp
    llfloaterobjectweights.cpp
    llfloateropenobject.cpp
    llfloatersimplesnapshot.cpp
    llfloaterpathfindingcharacters.cpp
    llfloaterpathfindingconsole.cpp
    llfloaterpathfindinglinksets.cpp
    llfloaterpathfindingobjects.cpp
    llfloaterpay.cpp
    # llfloaterperformance.cpp
    fsfloaterperformance.cpp # <FS:Beq> restore fs perf floater
    llfloaterperms.cpp
    llfloaterprofile.cpp
    llfloaterpreference.cpp
    # llfloaterpreferencesgraphicsadvanced.cpp
    llfloaterpreferenceviewadvanced.cpp
    llfloaterpreviewtrash.cpp
    llfloaterprofiletexture.cpp
    llfloaterproperties.cpp # <FS:Ansariel> Keep legacy properties floater
    llfloaterregiondebugconsole.cpp
    llfloaterregioninfo.cpp
    llfloaterreporter.cpp
    llfloaterregionrestarting.cpp
    llfloaterregionrestartschedule.cpp
    llfloatersavecamerapreset.cpp
    llfloatersaveprefpreset.cpp
    llfloatersceneloadstats.cpp
    llfloaterscriptdebug.cpp
    llfloaterscriptedprefs.cpp
    llfloaterscriptlimits.cpp
    llfloaterscriptrecover.cpp
    llfloatersearch.cpp
    llfloatersearchreplace.cpp
    llfloatersellland.cpp
    llfloatersettingscolor.cpp
    llfloatersettingsdebug.cpp
    llfloatersidepanelcontainer.cpp
    llfloaterslapptest.cpp
    llfloatersnapshot.cpp
    llfloaterspellchecksettings.cpp
    llfloatertelehub.cpp
    llfloatertestinspectors.cpp
    llfloatertestlistview.cpp
    llfloatertools.cpp
    llfloatertopobjects.cpp
    llfloatertos.cpp
    llfloatertoybox.cpp
    llfloatertranslationsettings.cpp
    llfloateruipreview.cpp
    llfloaterurlentry.cpp
    llfloatervoicevolume.cpp
    llfloaterwebcontent.cpp
    llfloaterwhitelistentry.cpp
    llfloaterwindowsize.cpp
    llfloaterworldmap.cpp
    llfolderviewmodelinventory.cpp
    llfollowcam.cpp
    llfriendcard.cpp
    llflyoutcombobtn.cpp
    llgesturelistener.cpp
    llgesturemgr.cpp
    llgiveinventory.cpp
    llglsandbox.cpp
    llgltffolderitem.cpp
    llgltffoldermodel.cpp
    llgltfmateriallist.cpp
    llgltfmaterialpreviewmgr.cpp
    llgroupactions.cpp
    llgroupiconctrl.cpp
    llgrouplist.cpp
    llgroupmgr.cpp
    llhasheduniqueid.cpp
    llhints.cpp
    llhttpretrypolicy.cpp
    llhudeffect.cpp
    llhudeffectbeam.cpp
    llhudeffectlookat.cpp
    llhudeffectpointat.cpp
    llhudeffecttrail.cpp
    llhudeffectblob.cpp
    llhudeffectresetskeleton.cpp
    llhudicon.cpp
    llhudmanager.cpp
    llhudnametag.cpp
    llhudobject.cpp
    llhudrender.cpp
    llhudtext.cpp
    llhudview.cpp
    llimagefiltersmanager.cpp
    llimhandler.cpp
    llimprocessing.cpp
    llimview.cpp
    llinspect.cpp
    llinspectavatar.cpp
    llinspectgroup.cpp
    llinspectobject.cpp
    llinspectremoteobject.cpp
    llinspecttexture.cpp
    llinspecttoast.cpp
    llinventorybridge.cpp
    llinventoryfilter.cpp
    llinventoryfunctions.cpp
    llinventorygallery.cpp
    llinventorygallerymenu.cpp
    llinventoryicon.cpp
    llinventoryitemslist.cpp
    llinventorylistener.cpp
    llinventorylistitem.cpp
    llinventorymodel.cpp
    llinventorymodelbackgroundfetch.cpp
    llinventoryobserver.cpp
    llinventorypanel.cpp
    lljoystickbutton.cpp
    llkeyconflict.cpp
    lllandmarkactions.cpp
    lllandmarklist.cpp
    lllegacyatmospherics.cpp
    lllistcontextmenu.cpp
    lllistview.cpp
    lllocalbitmaps.cpp
    lllocalgltfmaterials.cpp
    lllocationhistory.cpp
    lllocationinputctrl.cpp
    lllogchat.cpp
    llloginhandler.cpp
    lllogininstance.cpp
    llmachineid.cpp
    llmanip.cpp
    llmaniprotate.cpp
    llmanipscale.cpp
    llmaniptranslate.cpp
    llfloatermarketplace.cpp
    llmarketplacefunctions.cpp
    llmarketplacenotifications.cpp
    llmaterialeditor.cpp
    llmaterialmgr.cpp
    llmediactrl.cpp
    llmediadataclient.cpp
    llmenuoptionpathfindingrebakenavmesh.cpp
    llmeshrepository.cpp
    llmimetypes.cpp
    llmodelpreview.cpp
    llmorphview.cpp
    llmoveview.cpp
    llmutelist.cpp
    llnamebox.cpp
    llnameeditor.cpp
    llnamelistctrl.cpp
    llnavigationbar.cpp
    llfloaterimnearbychat.cpp
    llfloaterimnearbychathandler.cpp
    llfloaterimnearbychatlistener.cpp
    llnearbyvoicemoderation.cpp
    llnetmap.cpp
    llnotificationalerthandler.cpp
    llnotificationgrouphandler.cpp
    llnotificationhandlerutil.cpp
    llnotificationhinthandler.cpp
    llnotificationlistitem.cpp
    llnotificationlistview.cpp
    llnotificationmanager.cpp
    llnotificationofferhandler.cpp
    llnotificationscripthandler.cpp
    llnotificationstorage.cpp
    llnotificationtiphandler.cpp
    lloutfitgallery.cpp
    lloutfitslist.cpp
    lloutfitobserver.cpp
    lloutputmonitorctrl.cpp
    llpanelappearancetab.cpp
    llpanelavatar.cpp
    llpanelavatartag.cpp
    llpanelblockedlist.cpp
    llpanelclassified.cpp
    llpanelcontents.cpp
    llpaneldirbrowser.cpp
    llpaneldirclassified.cpp
    llpaneldirevents.cpp
    llpaneldirgroups.cpp
    llpaneldirland.cpp
    llpaneldirpeople.cpp
    llpaneldirplaces.cpp
    llpaneldirweb.cpp
    llpaneleditsky.cpp
    llpaneleditwater.cpp
    llpaneleditwearable.cpp
    llpanelemojicomplete.cpp
    llpanelenvironment.cpp
    llpaneleventinfo.cpp
    llpanelexperiencelisteditor.cpp
    llpanelexperiencelog.cpp
    llpanelexperiencepicker.cpp
    llpanelexperiences.cpp
    llpanelface.cpp
    llpanelgenerictip.cpp
    llpanelgroup.cpp
    llpanelgroupcreate.cpp
    llpanelgroupbulk.cpp
    llpanelgroupbulkban.cpp
    llpanelgroupexperiences.cpp
    llpanelgroupgeneral.cpp
    llpanelgroupinvite.cpp
    llpanelgrouplandmoney.cpp
    llpanelgroupnotices.cpp
    llpanelgrouproles.cpp
    llpanelhome.cpp
    llpanelland.cpp
    llpanellandaudio.cpp
    llpanellandmarkinfo.cpp
    llpanellandmarks.cpp
    llpanellandmedia.cpp
    llpanellogin.cpp
    llpanelloginlistener.cpp
    llpanelmaininventory.cpp
    llpanelmarketplaceinbox.cpp
    llpanelmarketplaceinboxinventory.cpp
    llpanelmediasettingsgeneral.cpp
    llpanelmediasettingspermissions.cpp
    llpanelmediasettingssecurity.cpp
    llpanelnearbymedia.cpp
    llpanelobject.cpp
    llpanelobjectinventory.cpp
    llpanelonlinestatus.cpp
    llpaneloutfitedit.cpp
    llpaneloutfitsinventory.cpp
    llpanelpeople.cpp
    llpanelpeoplemenus.cpp
    llpanelpermissions.cpp
    llpanelplaceinfo.cpp
    llpanelplaceprofile.cpp
    llpanelplaces.cpp
    llpanelplacestab.cpp
    llpanelpresetscamerapulldown.cpp
    llpanelpresetspulldown.cpp
    llpanelprimmediacontrols.cpp
    llpanelprofile.cpp
    llpanelprofileclassifieds.cpp
    llpanelprofilepicks.cpp
    llpanelsnapshot.cpp
    llpanelsnapshotinventory.cpp
    llpanelsnapshotlocal.cpp
    llpanelsnapshotoptions.cpp
    llpanelsnapshotpostcard.cpp
    llpanelsnapshotprofile.cpp
    llpanelteleporthistory.cpp
    llpaneltiptoast.cpp
    #llpaneltopinfobar.cpp # <FS:Zi> unused
    llpanelpulldown.cpp
    llpanelvoicedevicesettings.cpp
    llpanelvolume.cpp
    llpanelvolumepulldown.cpp
    llpanelwearing.cpp
    llparcelselection.cpp
    llparticipantlist.cpp
    llpatchvertexarray.cpp
    llpathfindingcharacter.cpp
    llpathfindingcharacterlist.cpp
    llpathfindinglinkset.cpp
    llpathfindinglinksetlist.cpp
    llpathfindingmanager.cpp
    llpathfindingnavmesh.cpp
    llpathfindingnavmeshstatus.cpp
    llpathfindingnavmeshzone.cpp
    llpathfindingobject.cpp
    llpathfindingobjectlist.cpp
    llpathfindingpathtool.cpp
    llpbrterrainfeatures.cpp
    llpersistentnotificationstorage.cpp
    llphysicsmotion.cpp
    llphysicsshapebuilderutil.cpp
    llpipelinelistener.cpp
    llplacesinventorybridge.cpp
    llplacesinventorypanel.cpp
    llplacesfolderview.cpp
    llpopupview.cpp
    llpostcard.cpp
    llpresetsmanager.cpp
    llpreview.cpp
    llpreviewanim.cpp
    llpreviewgesture.cpp
    llpreviewnotecard.cpp
    llpreviewscript.cpp
    llpreviewsound.cpp
    llpreviewtexture.cpp
    llproductinforequest.cpp
    llprogressview.cpp
    llrecentpeople.cpp
    llreflectionmap.cpp
    llreflectionmapmanager.cpp
    llheroprobemanager.cpp
    llregioninfomodel.cpp
    llregionposition.cpp
    llremoteparcelrequest.cpp
    llsaveoutfitcombobtn.cpp
    #llsaveoutfitcombobtn.cpp #<FS:Ansariel> Unused
    llscenemonitor.cpp
    llsceneview.cpp
    llscreenchannel.cpp
    llscripteditor.cpp
    llscriptfloater.cpp
    llscrollingpanelparam.cpp
    llscrollingpanelparambase.cpp
    llsculptidsize.cpp
    llsearchableui.cpp
    llsearchcombobox.cpp
    llsearchhistory.cpp
    llsecapi.cpp
    llsechandler_basic.cpp
    wolfkeystore.cpp
    llselectmgr.cpp
    llsetkeybinddialog.cpp
    llsettingspicker.cpp
    llsettingsvo.cpp
    llshareavatarhandler.cpp
    llsidepanelappearance.cpp
    llsidepanelinventory.cpp
    llsidepanelinventorysubpanel.cpp
    llsidepaneliteminfo.cpp
    llsidepaneltaskinfo.cpp
    llsidetraypanelcontainer.cpp
    llskinningutil.cpp
    llsky.cpp
    #llslurl.cpp #<FS:AW optional opensim support>
    llsnapshotlivepreview.cpp
    llspatialpartition.cpp
    llstatslistener.cpp
    llspeakers.cpp
    llspeakingindicatormanager.cpp
    llsplitbutton.cpp
    llsprite.cpp
    llstartup.cpp
    llstartuplistener.cpp
    llstatusbar.cpp
    llstylemap.cpp
    llsurface.cpp
    llsurfacepatch.cpp
    llsyntaxid.cpp
    llsyswellitem.cpp
    llsyswellwindow.cpp
    llteleporthistory.cpp
    llteleporthistorystorage.cpp
    llterrainpaintmap.cpp
    lltexturecache.cpp
    lltexturectrl.cpp
    lltexturefetch.cpp
    lltextureinfo.cpp
    lltextureinfodetails.cpp
    lltexturestats.cpp
    lltextureview.cpp
    llthumbnailctrl.cpp
    lltinygltfhelper.cpp
    lltoast.cpp
    lltoastalertpanel.cpp
    lltoastgroupnotifypanel.cpp
    lltoastimpanel.cpp
    lltoastnotifypanel.cpp
    lltoastpanel.cpp
    lltoastscripttextbox.cpp
    lltoastscriptquestion.cpp
    lltool.cpp
    lltoolbarview.cpp
    lltoolbrush.cpp
    lltoolcomp.cpp
    lltooldraganddrop.cpp
    lltoolface.cpp
    lltoolfocus.cpp
    lltoolgrab.cpp
    lltoolgun.cpp
    lltoolindividual.cpp
    lltoolmgr.cpp
    lltoolmorph.cpp
    lltoolobjpicker.cpp
    lltoolpie.cpp
    lltoolpipette.cpp
    lltoolplacer.cpp
    lltoolselect.cpp
    lltoolselectland.cpp
    lltoolselectrect.cpp
    lltracker.cpp
    lltrackpicker.cpp
    lltransientdockablefloater.cpp
    lltransientfloatermgr.cpp
    lltranslate.cpp
    lluiavatar.cpp
    lluilistener.cpp
    lluploaddialog.cpp
    llurl.cpp
    llurldispatcher.cpp
    llurldispatcherlistener.cpp
    llurlfloaterdispatchhandler.cpp
    llurlhistory.cpp
    llurllineeditorctrl.cpp
    llurlwhitelist.cpp
    llversioninfo.cpp
    llvvmquery.cpp
    llviewchildren.cpp
    llviewerassetstats.cpp
    llviewerassetstorage.cpp
    llviewerassettype.cpp
    llviewerassetupload.cpp
    llviewerattachmenu.cpp
    llvieweraudio.cpp
    llviewercamera.cpp
    llviewerchat.cpp
    llviewercontrol.cpp
    llviewercontrollistener.cpp
    llviewerdisplay.cpp
    llviewerdisplayname.cpp
    llviewerfloaterreg.cpp
    llviewerfoldertype.cpp
    llviewergenericmessage.cpp
    llviewergesture.cpp
    llviewerhelp.cpp
    llviewerhelputil.cpp
    llviewerhome.cpp
    llviewerinventory.cpp
    llviewerjoint.cpp
    llviewerjointattachment.cpp
    llviewerjointmesh.cpp
    llviewerjoystick.cpp
    llviewerinput.cpp
    llviewerlayer.cpp
    llviewermedia.cpp
    llviewermedia_streamingaudio.cpp
    llviewermediafocus.cpp
    llviewermenu.cpp
    llviewermenufile.cpp
    llviewermessage.cpp
    #llviewernetwork.cpp #<FS:AW optional opensim support>
    llviewerobject.cpp
    llviewerobjectlist.cpp
    llvieweroctree.cpp
    llviewerparcelaskplay.cpp
    llviewerparcelmedia.cpp
    llviewerparcelmediaautoplay.cpp
    llviewerparcelmgr.cpp
    llviewerparceloverlay.cpp
    llviewerpartsim.cpp
    llviewerpartsource.cpp
    llviewerregion.cpp
    llviewershadermgr.cpp
    llviewerstats.cpp
    llviewerstatsrecorder.cpp
    llviewertexlayer.cpp
    llviewertexteditor.cpp
    llviewertexture.cpp
    llviewertextureanim.cpp
    llviewertexturelist.cpp
    llviewerthrottle.cpp
    llviewerwearable.cpp
    llviewerwindow.cpp
    llviewerwindowlistener.cpp
    llvisualeffect.cpp
    llvlcomposition.cpp
    llvlmanager.cpp
    llvoavatar.cpp
    llvoavatarself.cpp
    llvocache.cpp
    llvograss.cpp
    llvoicecallhandler.cpp
    llvoicechannel.cpp
    llvoiceclient.cpp
    llvoicevisualizer.cpp
    llvoicewebrtc.cpp
    llvoinventorylistener.cpp
    llvopartgroup.cpp
    llvosky.cpp
    llvosurfacepatch.cpp
    llvotree.cpp
    llvovolume.cpp
    llvowater.cpp
    llvowlsky.cpp
    llwearableitemslist.cpp
    llwearablelist.cpp
    llweb.cpp
    llwebprofile.cpp
    llwind.cpp
    llwindowlistener.cpp
    llwlhandlers.cpp
    llworld.cpp
    llworldmap.cpp
    llworldmapmessage.cpp
    llworldmipmap.cpp
    llworldmapview.cpp
    llxmlrpclistener.cpp
    llxmlrpctransaction.cpp
    noise.cpp
    particleeditor.cpp
    permissionstracker.cpp
    pieautohide.cpp
    piemenu.cpp
    pieseparator.cpp
    pieslice.cpp
    pipeline.cpp
    qtoolalign.cpp
    quickprefs.cpp
    rlvactions.cpp
    rlvenvironment.cpp
    rlvcommon.cpp
    rlveffects.cpp
    rlvextensions.cpp
    rlvfloaters.cpp
    rlvhandler.cpp
    rlvhelper.cpp
    rlvinventory.cpp
    rlvlocks.cpp
    rlvui.cpp
    sanitycheck.cpp
    streamtitledisplay.cpp
    utilitybar.cpp
    wolfalbumart.cpp
    wolfbirds.cpp   # [BIRDS 2026-11-02] ticket 445
    wolfswimbubbles.cpp   # [SWIM BUBBLES 2026-11-02] ticket 346
    wolfnaturesounds.cpp   # [NATURE SOUNDS 2026-11-03] ticket 475
    wolfsealife.cpp   # [SEA LIFE 2026-11-03] ticket 499
    wolfkraken.cpp    # [KRAKEN 2026-11-17] ticket 823
    wolfmeteors.cpp   # [METEOR SHOWERS 2026-11-18] ticket 895
    wolfadaptivedrawdistance.cpp   # [ADAPTIVE DRAW DISTANCE 2026-11-18]
    wolfplanesound.cpp   # [PLANE SOUND 2026-11-15] ticket 865
    wolfundersea.cpp   # [UNDERSEA 2026-11-09] ticket 652
    wolfleaves.cpp   # [FALLING LEAVES 2026-11-10] ticket 718
    wolfweatherprops.cpp   # [WEATHER PROPS 2026-11-13] ticket 847
    wolfregiongroups.cpp   # [REGION GROUPS 2026-12-16] ticket 1384
    wolfoutfitlock.cpp     # [T964 2026-11-21] ticket 964 Lock What I'm Wearing
    wolfboatrock.cpp
    wolfflight.cpp
    wolfflightdeck.cpp
    wolfupdate.cpp
    wolfsteam.cpp
    wolfnaturalwater.cpp
    wolfparcelbitmap.cpp
    wolfobjectprops.cpp
    wolfobjectsweep.cpp            # [FAR DRAW PERF 2026-11-14] the shared incremental object pass
    wolffloatermeshupload.cpp
    wolffloaterlagdetector.cpp
    wolffloatercompass.cpp   # [WOLF COMPASS 2026-10-16]
    wolffloaterbugreport.cpp   # [WOLF BUG REPORT 2026-10-24] Report a Problem (ticket + viewer logs)
    wolfcrashreport.cpp   # [CRASH REPORTS 2026-10-28] crash stack / minidump, sent as a staff ticket next run
    wolflogscrub.cpp   # [CRASH REPORTS 2026-10-28] log scrub / tail / gzip shared with the Flea Report
    wolfmemorylog.cpp   # [W106 MEMLOG 2026-11-13] memory line once a minute + memory figures in the crash report
    wolffloaterdob.cpp   # [DOB IN THE VIEWER 2026-10-26] Your Date of Birth (asked after login when the account has none)
    wolffloatergreedy.cpp   # [GREEDY WINDOW 2026-11-10] Greedy, the dice game (ticket 721)
    wolfgreedyhud.cpp   # [W104 FEATFIX 2026-11-11] the Greedy HUD (Paul: "a HUD not a floater")
    wolfgreedysetup.cpp   # [GREEDY TABLE HERE 2026-11-11] "Put a Greedy table here", the set-up helper
    wolfgreedylocal.cpp   # [GREEDY COMPUTER PLAYER 2026-11-11] practice against the computer, played in the viewer
    wolffloatergames.cpp   # [WOLF GAMES 2026-12-02] ticket 820: 3D Arcade & Board Game Console
    wolfgamessetup.cpp   # [WOLF GAMES 2026-12-02] ticket 820: rez / deliver in-world game pieces
    wolfvrpipe.cpp   # [VR PIPE 2026-11-03] VR in the headset browser: LAN HTTPS/WebSocket server (no viewer headers)
    wolfvrpipe_video.cpp   # [VR PIPE 2026-11-03] test pattern + GStreamer H.264 (dlopen) / libjpeg encoders
    wolfvrdevice.cpp   # [VR SIMPLE 2026-11-03] the headset page id and browser name (no pairing)
    wolfvrstream.cpp   # [VR PIPE 2026-11-03] the setting, certificate, start/stop
    wolfvrscreen.cpp   # [VR BIG SCREEN 2026-11-03] the viewer window to the headset, its pointer and keys back
    wolfvkbridge.cpp   # [VULKAN BACKEND 2026-11-08] the Vulkan renderer: settings, swapchain, present, fall-back
    wolfvknative.cpp   # [NATIVE VULKAN 2026-11-26] native Vulkan renderer (zero OpenGL context)
    wolfvkscene.cpp    # [VULKAN BACKEND 2026-11-08] what Vulkan draws each frame
    wolfvkavatar.cpp    # [W114-VULKAN S4 2026-11-26] avatar draws of the G-buffer phase
    wolfvkmirror.cpp   # [VULKAN BACKEND 2026-11-08] Vulkan copies of the GL vertex buffers and textures it draws
    wolfvkresources.cpp   # [VK S6a 2026-11-26] Vulkan-owned vertex and index buffers, imported into OpenGL
    wolfvktextures.cpp   # [VK S6 2026-11-26] Vulkan-owned memory of the textures held by a raw OpenGL name
    wolfvkshare.cpp    # [SHARED IMAGES 2026-11-08] layers and semaphores shared between OpenGL and Vulkan
    wolfvkgbuffer.cpp  # [VULKAN G-BUFFER 2026-11-08] the G-buffer shared with Vulkan, geometry passes drawn by Vulkan
    wolfvkbrackettarget.cpp  # [W114-VULKAN S5 2026-11-26] the interceptor bracket's target interface; its sampled images
    wolfvkshadow.cpp  # [W114-VULKAN S5 2026-11-26] the shadow maps as Vulkan-owned depth images, shadow passes drawn by Vulkan
    wolfvraudio.cpp   # [VR AUDIO 2026-11-04] the viewer's sound to the headset, the headset mic into voice
    wolfvrui.cpp   # [VR CONTROLS 2026-11-04] the in-VR action bar: toolbar commands from the headset, their state back
    wolffloatervrstream.cpp   # [VR PIPE 2026-11-03] Wolf World > VR in Your Headset Browser
    qrcodegen/qrcodegen.cpp   # [VR PIPE 2026-11-03] Nayuki QR Code generator v1.8.0 (MIT), qrcodegen/SOURCES.md
    wolfvr_openh264.cpp   # [VR OPENH264 2026-11-03] Cisco OpenH264 driven directly, loaded at run time (openh264/SOURCES.md)
    wolfvrcodecfetch.cpp   # [VR OPENH264 2026-11-03] first-use download of Cisco's OpenH264 binary (licence: Cisco's own)
    wolfvr_yuv.cpp   # [W111 VIDEO 2026-11-24] RGBA -> NV12/I420 BT.709 for the H.264 encoders
    wolfrec_audioenc.cpp   # [W111 VIDEO 2026-11-24] video recorder: sound encoders (Opus via llwebrtc; AAC per platform)
    wolfrec_mp4.cpp   # [W111 VIDEO 2026-11-24] video recorder: the MP4 writer
    wolffloaterinvisallow.cpp   # [SELECTIVE INVISIBLE MODE 2026-10-30] Invisible Mode: People Who Can See Me
    wolfadultcontent.cpp   # [ADULT CONTENT 2026-10-26] the Adult Content region type (badges, refusals)
    wolffloateragecheck.cpp   # [ADULT CONTENT 2026-10-26] Wolf World > Age Check
    wolffloaterchooseavatar.cpp   # [STARTER AVATARS 2026-10-24] Choose an Avatar (the grid's starter looks)
    wolfspeed.cpp   # [WOLFSPEED 2026-10-17] Xenon's WolfSpeed
    wolfswim.cpp   # [WOLF SWIM 2026-10-20] swimming under the water
    wolfdjaudio.cpp
    wolfmediaaudio.cpp
    wolfcamerafx.cpp
    wolffx.cpp
    wolfdjdesk.cpp
    wolfdjchatcontrol.cpp
    wolfdjplayer.cpp
    wolffloaterdj.cpp
    wolffloaterdjplaylist.cpp
    wolffloaterdjshows.cpp         # [WOLF DJ 2026-10-16] My Shows: listener history
    wolffloaterweatherreport.cpp
    wolffloatergraphicshelper.cpp
    wolfbuilder.cpp
    wolffloaterbuilder.cpp
    wolffloaterimportworlds.cpp # [IMPORT WORLDS 2026-10-18] Build > Import worlds...
    llfloaterwolfavatars.cpp # [WOLFAVATARS 2026-10-20] Wolf World > WolfAvatars...
    wolffloaternpc.cpp   # [WOLFNPC 2026-10-24] Wolf World > WolfNPC...
    wolffloaternpcgame.cpp   # [WOLFNPC ROUND 3 2026-10-24] Edit > Game (quests, dialogues, trader, pet, events, touch)
    wolffloaternpcmind.cpp   # [WOLFNPC ROUND 4 2026-10-24] Edit > Learning (knowledge, skills, changes) and Places (places, tools)
    wolfnpc.cpp   # [WOLFNPC 2026-10-24] the region link (GenericMessage wolfnpc / WolfNPC)
    wolfnpcships.cpp   # [NPC SHIPS 2026-11-01] the WolfNPC window's NPC ships tab (wolf-naval, PROTOCOL.md §30)
    wolffloaterchat.cpp      # [WOLF CHAT 2026-10-20] Wolf World > Wolf Chat: group text + voice channels
    wolfvoicediag.cpp        # [2026-10-22] voice debug mode (Wolf Chat room reports)
    wolfimportflow.cpp # [IMPORT WORLDS 2026-10-18] the import flow shared with the Adventure Studio
    wolffloaterenvironment.cpp
    wolfenvironmentstate.cpp
    wolfenvironmentrender.cpp
    wolfeepreference.cpp
    wolfcloudgenus.cpp
    wolfcloudclearance.cpp   # [CLOUDS CLEAR OF BUILDS 2026-10-26] clouds never cover anyone's builds
    wolfexposure.cpp
    wolftkatmosphere.cpp
    wolftkclouds.cpp
    wolffloaterwatchwolf.cpp
    wolffloaterexperiences.cpp   # [WolfViewer 2026-10-14] Experiences welcome chooser
    wolfexperiencecarousel.cpp   # [2026-11-21] Wolf Experiences' 3D carousel
    wolfspacesky.cpp   # [2026-11-21] the map's sky, shared
    wolffloaterphotoeffects.cpp
    wolfmeshupload.cpp
    wolfmiddaysky.cpp
    wolfscreenshare.cpp
    wolfaltitudesky.cpp
    wolffarground.cpp
    wolffarproxy.cpp
    wolffarterrain.cpp
    wolfaurora.cpp
    wolfweather.cpp
    wolfspanscreens.cpp
    wolffloaterairports.cpp
    wolfsuitcase.cpp
    wolfinvisible.cpp
    wolfviewerkey.cpp
    wolflandsandbox.cpp
    wolflightning.cpp
    wolfaimode.cpp
    wolffloateraimode.cpp
    wolfspeech.cpp
    wolfvoicemessage.cpp
    wolffloaterimtranslate.cpp
    wolfoceanfft.cpp
    wolfwakefield.cpp
    wolfwaterfield.cpp
    wolfsunterrain.cpp
    wolfautoenvironment.cpp
    wolfregionwolfenvironments.cpp
    wolfpassingplanes.cpp
    wolfestateaccess.cpp
    wolfregionweather.cpp
    wolfhurricane.cpp
    wolfframegovernor.cpp
    wolfsubpixelcull.cpp
    wolfshadowbatch.cpp
    wolfstaticshadowbatch.cpp
    wolfradiostations.cpp
    wolffloaterradio.cpp
    wolffloaterroleplay.cpp
    wolfgame.cpp
    wolfgamehud.cpp
    wolfadventure.cpp              # [WOLF ADVENTURE P1 2026-10-16] adventure messages, verbs, stage
    wolfadventureconsole.cpp       # [WOLF ADVENTURE P1 2026-10-16] the Journal page, honour, settings
    wolfadventurehud.cpp           # [WOLF ADVENTURE P1 2026-10-16] stage, objective line, cards, handouts
    wolfadventuretalk.cpp          # [WOLF ADVENTURE P2 2026-10-16] the talk panel
    wolfadventureplay.cpp          # [WOLF ADVENTURE P4 2026-10-16] rolls, dice, turns, quiz, gm overlays
    wolffloateradventurestudio.cpp # [WOLF ADVENTURE P1 2026-10-16] Adventure Studio Lite
    wolffloateradventurestudioai.cpp # [WOLF ADVENTURE P2 2026-10-16] Studio: AI and voice, cast talk, book, run
    wolffloateradventurestudioedit.cpp # [WOLF ADVENTURE P3 2026-10-16] Studio: outline, cast, places, story, rules, lore, test play
    wolftooladventureplace.cpp # [WOLF ADVENTURE P3 2026-10-16] Studio: the in-world place tool
    wolffloatertunnels.cpp # [WOLF TUNNELS 2026-10-21] the Tunnel tool: walkable spaces under the terrain
    wolffloaterskylevels.cpp # [WOLF SKY LEVELS 2026-11-05] ticket 541: the Sky Land window
    wolfterrainlevels.cpp    # [WOLF SKY LEVELS 2026-11-05] ticket 541: sky levels, a region's extra native terrain
    wolffloaterseatunnels.cpp # [WOLF SEA TUNNEL 2026-10-28] Sea Tunnels: air-filled glass tubes under the sea
    wolffloateranimator.cpp    # [WOLF ANIMATOR 2026-11-05] Wolf Animator: describe a movement, get an animation in your inventory (ticket 547)
    wolffloaterbuildinggen.cpp # [BUILDING GENERATOR 2026-11-01] Building Generator: describe a building, the yard plans, builds and delivers it
    wolffloorplancanvas.cpp    # [FLOORPLAN 2026-12-19] 2D multi-floor plan designer canvas (wolf_floorplan_v1)
    wolfpicture.cpp            # [PICTURE 2026-11-22] a resident's own reference picture (Building Generator, Create with AI)
    wolffloaterplanebuilder.cpp # [PLANE BUILDER 2026-11-01] Plane Builder: design a fighter, the yard builds and delivers it
    wolffloatershipbuilder.cpp # [SHIP BUILDER 2026-10-29] Ship Builder: design a ship, the shipyard builds and delivers her
    wolffloaterraildepartures.cpp # [RAIL BRAIN 2026-11-20] Railway Departures: a station's board from its railway's one timetable
    wolffloatertrainbuilder.cpp # [TRAIN BUILDER 2026-11-14] Train Builder: choose and make a train, the yard builds and delivers it
    wolfdryvolumes.cpp # [WOLF SEA TUNNEL 2026-10-28] wolfdry prims and tunnel boxes: no water fog / surface inside
    wolffloateradventurestudiowizard.cpp # [WOLF ADVENTURE AUDIT 2026-10-17] Studio: the "Start here" wizard
    wolffloateradventurestudioflow.cpp # [WOLF STORY FIRST 2026-10-17] Studio: the helper conversation and the flowchart
    wolffloateradventureguide.cpp # [WOLF ADVENTURE AUDIT 2026-10-17] the Guide docked beside the Studio
    wolffloateradventuregm.cpp     # [WOLF ADVENTURE P4 2026-10-16] GM Console
    wolffloateradventureteacher.cpp # [WOLF ADVENTURE P4 2026-10-16] Teacher Console
    wolfwavezones.cpp
    wolfweatherprofile.cpp
    wolfweathersound.cpp
    wolfsoundeffects.cpp   # [SOUND EFFECTS 2026-11-06]
    wolffloatersoundeffects.cpp   # [SOUND EFFECTS 2026-11-06]
    wolffloatervulkan.cpp   # [VULKAN BACKEND 2026-11-08] Wolf World > Vulkan Renderer
    wolffloaterrecorder.cpp   # [W111 VIDEO 2026-11-24] Video Recorder window
    wolffloatermachinima.cpp  # Machinima Studio multi-cam switcher window
    wolfmachinima.cpp         # Machinima Studio multi-camera & Auto-Director engine
    wolfrecorder.cpp   # [W111 VIDEO 2026-11-24] Video Recorder: capture, sound mix, encoding thread
    wolfrecordprivacy.cpp   # [RECORDING PRIVACY 2026-11-25] ticket 1060: "Don't include me in other people's recordings"
    wolfimsync.cpp          # [WOLF IM SYNC 2026-12-14] V26.5 encrypted 14-day IM history sync & privacy controls
    wolfsecretstore.cpp     # Encrypted secret storage (gSecAPIHandler) for API keys & OAuth tokens
    wolfskis.cpp   # [SKIS 2026-11-06]
    wolfskihud.cpp   # [SKIS 2026-11-06]
    wolffloaterskis.cpp   # [SKIS 2026-11-06]
    wolffloaterhuds.cpp   # [HUDS BUTTON 2026-11-10]
    wolffloatertutorials.cpp   # [TUTORIALS 2026-11-13] ticket 847
    wolffloaterweatherprops.cpp   # [WEATHER PROPS 2026-11-13] ticket 847
    wolffloaterregiongroups.cpp   # [REGION GROUPS 2026-12-16] ticket 1384
    wolfai.cpp
    wolfairports.cpp
    wolflslcomplete.cpp
    wolfterraingrass.cpp
    wolfterraintrees.cpp
    wolfterrainpaint.cpp
    wolfterrainmeshexport.cpp
    wolfterrainlayers.cpp
    wolfcave.cpp
    wolfcavelights.cpp # [WOLF CAVE LIGHTS 2026-10-23] Light up: lamps through caves and tunnels
    wolfdigprogress.cpp # [2026-10-23] the painted working plate (mole, step words, real progress) of the Tunnel tool and Cave Builder
    wolfburrow.cpp # [WOLF BURROW 2026-10-23] the painted look of the Tunnel tool, the Cave Builder and the Build window strip
    wolfterrainwriter.cpp # [WOLF TERRAFORM 2026-10-23] the exact-height terrain writer shared by the Cave Builder and Terraform
    wolfterraincap.cpp # [WOLF TERRAFORM 2026-10-23 Phase 3] the writer's fast route, the region's WolfTerraform capability
    wolfterraform.cpp # [WOLF TERRAFORM 2026-10-23] the Terraform tools: plans, history (Undo / Redo), jobs
    wolffloaterterraform.cpp # [WOLF TERRAFORM 2026-10-23] the Terraform window
    wolffloaterlifts.cpp # [WOLF LIFTS 2026-11-10] Cable Cars and Ski Lifts (ticket 691)
    wolffloatercoasters.cpp # [WOLF COASTERS 2026-12-30] Roller Coasters and Waterslides (ticket 1537)
    wolffloatertrack.cpp # [TRACK TOOL 2026-11-14] Lay Railway Track
    wolffloaterroads.cpp # Build Roads, Bridges & Tunnels
    wolfsnowtracks.cpp # Sliding GPU snow track deformation field
    wolffloaterfishing.cpp # [WOLF FISHING 2026-11-10] Fishing (ticket 679)
    wolffishingoverlay.cpp # [FISHING OVERLAY 2026-11-11] Fishing on the screen
    wolfsurfcurl.cpp
    wolfmapglobe.cpp
    wolfmaplive.cpp
    wolfmapchart.cpp
    wolfmapoverlays.cpp
    wolfdrive.cpp
    wolfborder.cpp   # [BORDER GUARD 2026-10-16]
    wolfloadingnotice.cpp   # [WOLF VISITOR SEES 2026-10-18]
    wolfdashboard.cpp
    wolfair.cpp
    wolfhelm.cpp
    wolfhelmhud.cpp
    wolfstarbase.cpp
    wolfstarfold.cpp
    wolfstarfolddeck.cpp
    wolftraincab.cpp
    wolfhudkit.cpp
    wolfhudscale.cpp
    wolfvehiclerez.cpp
    wolffloaterdrivecontrols.cpp
    NACLantispam.cpp
    NACLfloaterexploresounds.cpp
    )

# <FS:TJ> Keep Vivox only for OpenSim viewers
if (OPENSIM)
    list(APPEND viewer_SOURCE_FILES
        llvoicevivox.cpp
        )
endif ()
# </FS:TJ>

# <FS:Ansariel> Group GLTF files into their subfolders
set(viewer_GLTF_SOURCE_FILES
    gltf/asset.cpp
    gltf/accessor.cpp
    gltf/primitive.cpp
    gltf/animation.cpp
    gltf/llgltfloader.cpp
    )

source_group("Source Files\\GLTF" FILES ${viewer_GLTF_SOURCE_FILES})
list(APPEND viewer_SOURCE_FILES ${viewer_GLTF_SOURCE_FILES})
# </FS:Ansariel> Group GLTF files into their subfolders

if (OPENSIM)
    list(APPEND viewer_SOURCE_FILES
                fsgridhandler.cpp
                fsslurl.cpp
        )
else (OPENSIM)
    list(APPEND viewer_SOURCE_FILES
                llslurl.cpp
                llviewernetwork.cpp
        )
endif (OPENSIM)

set(VIEWER_BINARY_NAME "firestorm-bin" CACHE STRING
    "The name of the viewer executable to create.")

set(viewer_HEADER_FILES
    CMakeLists.txt
    ViewerInstall.cmake

# <Add FS includes below this line>
    alfloaterregiontracker.h
    animationexplorer.h
    ao.h
    aoengine.h
    aoset.h
    chatbar_as_cmdline.h
    daeexport.h
    dialogstack.h
    exoflickr.h
    exoflickrauth.h
    fsprimfeedauth.h
    exogroupmutelist.h
    floatermedialists.h
    fsareasearch.h
    fsareasearchmenu.h
    fsassetblacklist.h
    fsavatarrenderpersistence.h
    fsavatarsearchmenu.h
    fsblocklistmenu.h
    fschathistory.h
    fschatoptionsmenu.h
    fschatparticipants.h
    fsdispatchclassifiedclickthrough.h
    fscommon.h
    fsconsoleutils.h
    fscontactsfriendsmenu.h
    fsdata.h
    fsdroptarget.h
    fsexportperms.h
    fsfloateraddtocontactset.h
    fsfavoritegroups.h
    fsinventorycustomtabs.h
    fsfloaterassetblacklist.h
    fsfloateravatarrendersettings.h
    fsfloaterbigpreview.h
    fsfloaterblocklist.h
    fsfloatercontacts.h
    fsfloatercontactsetconfiguration.h
    fsfloaterexport.h
    fsfloatergroup.h
    fsfloatergrouptitles.h
    fsgrouptitleregionmgr.h
    fsfloaterimport.h
    fsfloaterim.h
    fsfloaterimcontainer.h
    fsfloaternearbychat.h
    fsfloateravataralign.h
    fsfloaterpartialinventory.h
    fsfloaterplacedetails.h
    fsfloaterposer.h
    fsfloaterposestand.h
    fsfloaterprotectedfolders.h
    fsfloaterradar.h
    fsfloatersearch.h
    fsfloatersplashscreensettings.h
    fsfloaterstatistics.h
    fsfloaterstreamtitle.h
    fsfloaterteleporthistory.h
    fsfloatervoicecontrols.h
    fsfloatervolumecontrols.h
    fsfloatervramusage.h
    fsfloaterwearablefavorites.h
    fsfloaterwhitelisthelper.h
    fsjointpose.h
    fsgridhandler.h
    fskeywords.h
    fslslbridge.h
    fslslbridgerequest.h
    fslslpreproc.h
    fslslpreprocviewer.h
    fsmoneytracker.h
    fsmaniprotatejoint.h
    fsmaniptranslatejoint.h
    fsnamelistavatarmenu.h
    fsnearbychatbarlistener.h
    fsnearbychatcontrol.h
    fsnearbychathub.h
    fsnearbychatvoicemonitor.h
    fsnewitemctrl.h
    fspanelblocklist.h
    fspanelcontactsets.h
    fspanelface.h
    fspanelimcontrolpanel.h
    fspanellogin.h
    fspanelpreferenceuisounds.h
    fspanelprefs.h
    fspanelradar.h
    fsparticipantlist.h
    fspose.h
    fsposeranimator.h
	fsposestate.h
    fsposingmotion.h
    fsprimfeedauth.h
    fsradar.h
    fsradarentry.h
    fsradarlistctrl.h
    fsradarmenu.h
    fsregioncross.h
    fsscriptlibrary.h
    fsscrolllistctrl.h
    fsslurl.h
    fsslurlcommand.h
    fstransporterfx.h
    fsvirtualtrackpad.h
    fswolfwater.h
    fsworldmapmessage.h
    lggbeamcolormapfloater.h
    lggbeammapfloater.h
    lggbeammaps.h
    lggbeamscolors.h
    lggcontactsets.h
    lfsimfeaturehandler.h
    llflickrconnect.h
    llfloaterflickr.h
    fsprimfeedconnect.h
    fsfloaterprimfeed.h
    # <FS:Ansariel> [Legacy Bake]
    llagentwearablesfetch.h
    omnifilter.h
    omnifilterengine.h
    vjlocalmesh.h
    vjfloaterlocalmesh.h
    fslocalmeshimportbase.h
    vjlocalmeshimportdae.h
    fslocalmeshimportgltf.h

    gltfscenemanager.h
    groupchatlistener.h
    # <FS:Ansariel> Group GLTF files into their subfolders
    #gltf/asset.h
    #gltf/accessor.h
    #gltf/buffer_util.h
    #gltf/primitive.h
    #gltf/animation.h
    #gltf/llgltfloader.h
    # </FS:Ansariel> Group GLTF files into their subfolders
    llaccountingcost.h
    llaccountingcostmanager.h
    llaisapi.h
    llagent.h
    llagentaccess.h
    llagentbenefits.h
    llagentcamera.h
    llagentdata.h
    llagentlanguage.h
    llagentlistener.h
    llagentpicksinfo.h
    llagentpilot.h
    llagentui.h
    llagentwearables.h
    llanimstatelabels.h
    llappcorehttp.h
    llappearance.h
    llappearancelistener.h
    llappearancemgr.h
    llappviewer.h
    llappviewerlistener.h
    llattachmentsmgr.h
    llaudiosourcevo.h
    llautoreplace.h
    llavataractions.h
    llavatariconctrl.h
    llavatarlist.h
    llavatarlistitem.h
    llavatarpropertiesprocessor.h
    llavatarrenderinfoaccountant.h
    llavatarrendernotifier.h
    llblockedlistitem.h
    llblocklist.h
    llbox.h
    llbuycurrencyhtml.h
    llcallingcard.h
    llcapabilityprovider.h
    llchannelmanager.h
    llchatbar.h
    llchathistory.h
    llchatitemscontainerctrl.h
    llchatmsgbox.h
    llchiclet.h
    llchicletbar.h
    llclassifiedinfo.h
    llcofwearables.h
    llcolorswatch.h
    llcommanddispatcherlistener.h
    llcommandhandler.h
    llcommandlineparser.h
    llcommunicationchannel.h
    llcompilequeue.h
    llconfirmationmanager.h
    llcontrolavatar.h
    llconversationlog.h
    llconversationloglist.h
    llconversationloglistitem.h
    llconversationmodel.h
    llconversationview.h
    llcurrencyuimanager.h
    llcylinder.h
    lldateutil.h
    lldebugmessagebox.h
    lldebugview.h
    lldeferredsounds.h
    lldelayedgestureerror.h
    lldirpicker.h
    lldonotdisturbnotificationstorage.h
    lldndbutton.h
    lldrawable.h
    lldrawpool.h
    lldrawpoolalpha.h
    lldrawpoolavatar.h
    lldrawpoolbump.h
    lldrawpoolmaterials.h
    lldrawpoolpbropaque.h
    lldrawpoolsimple.h
    lldrawpoolsky.h
    lldrawpoolterrain.h
    lldrawpooltree.h
    lldrawpoolwater.h
    lldrawpoolwlsky.h
    lldrawpoolwaterexclusion.h
    lldynamictexture.h
    llemote.h
    llenvironment.h
    llestateinfomodel.h
    lleventnotifier.h
    lleventpoll.h
    llexpandabletextbox.h
    llexperiencelog.h
    llexternaleditor.h
    llface.h
    llfasttimerview.h
    llfavoritesbar.h
    llfeaturemanager.h
    llfetchedgltfmaterial.h
    llfilepicker.h
    llfilteredwearablelist.h
    llfirstuse.h
    llflexibleobject.h
    llfloater360capture.h
    llfloaterabout.h
    llfloateravatarwelcomepack.h
    llfloaterbvhpreview.h
    llfloateraddpaymentmethod.h
    llfloaterauction.h
    llfloaterautoreplacesettings.h
    llfloateravatarpicker.h
    llfloateravatarrendersettings.h
    llfloateravatartextures.h
    llfloaterbanduration.h
    llfloaterbeacons.h
    llfloaterbuildoptions.h
    llfloaterbulkpermission.h
    llfloaterbulkupload.h
    llfloaterbump.h
    llfloaterbuy.h
    llfloaterbuycontents.h
    llfloaterbuycurrency.h
    llfloaterbuycurrencyhtml.h
    llfloaterbuyland.h
    llfloatercamerapresets.h
    llfloaterchangeitemthumbnail.h
    llfloaterchatmentionpicker.h
    llfloatercamera.h
    llfloaterchatvoicevolume.h
    llfloaterclassified.h
    llfloatercolorpicker.h
    llfloaterconversationlog.h
    llfloaterconversationpreview.h
    llfloatercreatelandmark.h
    llfloaterdeleteprefpreset.h
    llfloaterdestinations.h
    llfloaterdirectory.h
    llfloaterdisplayname.h
    llfloatereditenvironmentbase.h
    llfloatereditextdaycycle.h
    llfloateremojipicker.h
    llfloaterenvironmentadjust.h
    llfloaterevent.h
    llfloaterexperiencepicker.h
    llfloaterexperienceprofile.h
    llfloaterexperiences.h
    llfloaterfixedenvironment.h
    llfloaterfonttest.h
    llfloaterforgetuser.h
    llfloatergesture.h
    llfloatergltfasseteditor.h
    llfloatergodtools.h
    llfloatergotoline.h
    llfloatergridstatus.h
    llfloatergroupbulkban.h
    llfloatergroupinvite.h
    llfloatergroups.h
    llfloaterhandler.h
    llfloaterhelpbrowser.h
    llfloaterhoverheight.h
    llfloaterhowto.h
    llfloaterhud.h
    llfloaterimagepreview.h
    llfloaterimnearbychat.h
    llfloaterimnearbychathandler.h
    llfloaterimnearbychatlistener.h
    llfloaterimsessiontab.h
    llfloaterimsession.h
    llfloaterimcontainer.h
    llfloaterinspect.h
    llfloaterinventorysettings.h
    llfloaterinventorythumbnailshelper.h
    llfloaterjoystick.h
    llfloaterlagmeter.h
    llfloaterland.h
    llfloaterlandholdings.h
    llfloaterlinkreplace.h
    llfloaterloadprefpreset.h
    llfloatermap.h
    llfloatermarketplace.h
    llfloatermarketplacelistings.h
    llfloatermediasettings.h
    llfloatermemleak.h
    llfloatermodelpreview.h
    llfloatermodeluploadbase.h
    llfloatermyscripts.h
    llfloatermyenvironment.h
    llfloaternamedesc.h
    llfloaternewfeaturenotification.h
    llfloaternotificationsconsole.h
    llfloaternotificationstabbed.h
    llfloaterobjectweights.h
    llfloateropenobject.h
    llfloatersimplesnapshot.h
    llfloaterpathfindingcharacters.h
    llfloaterpathfindingconsole.h
    llfloaterpathfindinglinksets.h
    llfloaterpathfindingobjects.h
    llfloaterpay.h
    # llfloaterperformance.h <FS:Beq/> replaced with fs version due to large changes and likelihood that LL version will not release.
    fsfloaterperformance.h
    llfloaterperms.h
    llfloaterprofile.h
    llfloaterpreference.h
    # llfloaterpreferencesgraphicsadvanced.h
    llfloaterpreferenceviewadvanced.h
    llfloaterpreviewtrash.h
    llfloaterprofiletexture.h
    llfloaterproperties.h # <FS:Ansariel> Keep legacy properties floater
    llfloaterregiondebugconsole.h
    llfloaterregioninfo.h
    llfloaterreporter.h
    llfloaterregionrestarting.h
    llfloaterregionrestartschedule.h
    llfloatersavecamerapreset.h
    llfloatersaveprefpreset.h
    llfloatersceneloadstats.h
    llfloaterscriptdebug.h
    llfloaterscriptedprefs.h
    llfloaterscriptlimits.h
    llfloaterscriptrecover.h
    llfloatersearch.h
    llfloatersearchreplace.h
    llfloatersellland.h
    llfloatersettingscolor.h
    llfloatersettingsdebug.h
    llfloatersidepanelcontainer.h
    llfloaterslapptest.h
    llfloatersnapshot.h
    llfloaterspellchecksettings.h
    llfloatertelehub.h
    llfloatertestinspectors.h
    llfloatertestlistview.h
    llfloatertools.h
    llfloatertopobjects.h
    llfloatertos.h
    llfloatertoybox.h
    llfloatertranslationsettings.h
    llfloateruipreview.h
    llfloaterurlentry.h
    llfloatervoicevolume.h
    llfloaterwebcontent.h
    llfloaterwhitelistentry.h
    llfloaterwindowsize.h
    llfloaterworldmap.h
    llfolderviewmodelinventory.h
    llfollowcam.h
    llfriendcard.h
    llflyoutcombobtn.h
    llgesturelistener.h
    llgesturemgr.h
    llgiveinventory.h
    llgltffolderitem.h
    llgltffoldermodel.h
    llgltfmateriallist.h
    llgltfmaterialpreviewmgr.h
    llgroupactions.h
    llgroupiconctrl.h
    llgrouplist.h
    llgroupmgr.h
    llhasheduniqueid.h
    llhints.h
    llhttpretrypolicy.h
    llhudeffect.h
    llhudeffectbeam.h
    llhudeffectlookat.h
    llhudeffectpointat.h
    llhudeffecttrail.h
    llhudeffectblob.h
    llhudeffectresetskeleton.h
    llhudicon.h
    llhudmanager.h
    llhudnametag.h
    llhudobject.h
    llhudrender.h
    llhudtext.h
    llhudview.h
    llimagefiltersmanager.h
    llimprocessing.h
    llimview.h
    llinspect.h
    llinspectavatar.h
    llinspectgroup.h
    llinspectobject.h
    llinspectremoteobject.h
    llinspecttexture.h
    llinspecttoast.h
    llinventorybridge.h
    llinventoryfilter.h
    llinventoryfunctions.h
    llinventorygallery.h
    llinventorygallerymenu.h
    llinventoryicon.h
    llinventoryitemslist.h
    llinventorylistener.h
    llinventorylistitem.h
    llinventorymodel.h
    llinventorymodelbackgroundfetch.h
    llinventoryobserver.h
    llinventorypanel.h
    lljoystickbutton.h
    llkeyconflict.h
    lllandmarkactions.h
    lllandmarklist.h
    lllightconstants.h
    lllistcontextmenu.h
    lllistview.h
    lllocalbitmaps.h
    lllocalgltfmaterials.h
    lllocationhistory.h
    lllocationinputctrl.h
    lllogchat.h
    llloginhandler.h
    lllogininstance.h
    llmachineid.h
    llmanip.h
    llmaniprotate.h
    llmanipscale.h
    llmaniptranslate.h
    llmarketplacefunctions.h
    llmarketplacenotifications.h
    llmaterialeditor.h
    llmaterialmgr.h
    llmediactrl.h
    llmediadataclient.h
    llmenuoptionpathfindingrebakenavmesh.h
    llmeshrepository.h
    llmimetypes.h
    llmodelpreview.h
    llmorphview.h
    llmoveview.h
    llmutelist.h
    llnamebox.h
    llnameeditor.h
    llnamelistctrl.h
    llnavigationbar.h
    llnearbyvoicemoderation.h
    llnetmap.h
    llnotificationhandler.h
    llnotificationlistitem.h
    llnotificationlistview.h
    llnotificationmanager.h
    llnotificationstorage.h
    lloutfitgallery.h
    lloutfitslist.h
    lloutfitobserver.h
    lloutputmonitorctrl.h
    llpanelappearancetab.h
    llpanelavatar.h
    llpanelavatartag.h
    llpanelblockedlist.h
    llpanelclassified.h
    llpanelcontents.h
    llpaneldirbrowser.h
    llpaneldirclassified.h
    llpaneldirevents.h
    llpaneldirgroups.h
    llpaneldirland.h
    llpaneldirpeople.h
    llpaneldirplaces.h
    llpaneldirweb.h
    llpaneleditsky.h
    llpaneleditwater.h
    llpaneleditwearable.h
    llpanelemojicomplete.h
    llpanelenvironment.h
    llpaneleventinfo.h
    llpanelexperiencelisteditor.h
    llpanelexperiencelog.h
    llpanelexperiencepicker.h
    llpanelexperiences.h
    llpanelface.h
    llpanelgenerictip.h
    llpanelgroup.h
    llpanelgroupcreate.h
    llpanelgroupbulk.h
    llpanelgroupbulkimpl.h
    llpanelgroupbulkban.h
    llpanelgroupexperiences.h
    llpanelgroupgeneral.h
    llpanelgroupinvite.h
    llpanelgrouplandmoney.h
    llpanelgroupnotices.h
    llpanelgrouproles.h
    llpanelhome.h
    llpanelland.h
    llpanellandaudio.h
    llpanellandmarkinfo.h
    llpanellandmarks.h
    llpanellandmedia.h
    llpanellogin.h
    llpanelloginlistener.h
    llpanelmaininventory.h
    llpanelmarketplaceinbox.h
    llpanelmarketplaceinboxinventory.h
    llpanelmediasettingsgeneral.h
    llpanelmediasettingspermissions.h
    llpanelmediasettingssecurity.h
    llpanelnearbymedia.h
    llpanelobject.h
    llpanelobjectinventory.h
    llpanelonlinestatus.h
    llpaneloutfitedit.h
    llpaneloutfitsinventory.h
    llpanelpeople.h
    llpanelpeoplemenus.h
    llpanelpermissions.h
    llpanelplaceinfo.h
    llpanelplaceprofile.h
    llpanelplaces.h
    llpanelplacestab.h
    llpanelpresetscamerapulldown.h
    llpanelpresetspulldown.h
    llpanelprimmediacontrols.h
    llpanelprofile.h
    llpanelprofileclassifieds.h
    llpanelprofilepicks.h
    llpanelsnapshot.h
    llpanelteleporthistory.h
    llpaneltiptoast.h
    llpanelpulldown.h
    llpanelvoicedevicesettings.h
    #llpaneltopinfobar.h # <FS:Zi> unused
    llpanelvolume.h
    llpanelvolumepulldown.h
    llpanelwearing.h
    llparcelselection.h
    llparticipantlist.h
    llpatchvertexarray.h
    llpathfindingcharacter.h
    llpathfindingcharacterlist.h
    llpathfindinglinkset.h
    llpathfindinglinksetlist.h
    llpathfindingmanager.h
    llpathfindingnavmesh.h
    llpathfindingnavmeshstatus.h
    llpathfindingnavmeshzone.h
    llpathfindingobject.h
    llpathfindingobjectlist.h
    llpathfindingpathtool.h
    llpbrterrainfeatures.h
    llpersistentnotificationstorage.h
    llphysicsmotion.h
    llphysicsshapebuilderutil.h
    llpipelinelistener.h
    llplacesinventorybridge.h
    llplacesinventorypanel.h
    llplacesfolderview.h
    llpopupview.h
    llpostcard.h
    llpresetsmanager.h
    llpreview.h
    llpreviewanim.h
    llpreviewgesture.h
    llpreviewnotecard.h
    llpreviewscript.h
    llpreviewsound.h
    llpreviewtexture.h
    llproductinforequest.h
    llprogressview.h
    llrecentpeople.h
    llreflectionmap.h
    llreflectionmapmanager.h
    llheroprobemanager.h
    llregioninfomodel.h
    llregionposition.h
    llremoteparcelrequest.h
    llresourcedata.h
    llrootview.h
    #llsavedsettingsglue.h #<FS:Ansariel> Unused
    llscenemonitor.h
    llsceneview.h
    llscreenchannel.h
    llscripteditor.h
    llscriptfloater.h
    llscriptruntimeperms.h
    llscrollingpanelparam.h
    llscrollingpanelparambase.h
    llsculptidsize.h
    llsearchableui.h
    llsearchcombobox.h
    llsearchhistory.h
    llsecapi.h
    llsechandler_basic.h
    wolfkeystore.h
    llselectmgr.h
    llsetkeybinddialog.h
    llsettingspicker.h
    llsettingsvo.h
    llsidepanelappearance.h
    llsidepanelinventory.h
    llsidepanelinventorysubpanel.h
    llsidepaneliteminfo.h
    llsidepaneltaskinfo.h
    llsidetraypanelcontainer.h
    llskinningutil.h
    llsky.h
    llslurl.h
    llsnapshotlivepreview.h
    llsnapshotmodel.h
    llspatialpartition.h
    llstatslistener.h
    llspeakers.h
    llspeakingindicatormanager.h
    llsplitbutton.h
    llsprite.h
    llstartup.h
    llstartuplistener.h
    llstatusbar.h
    llstylemap.h
    llsurface.h
    llsurfacepatch.h
    llsyntaxid.h
    llsyswellitem.h
    llsyswellwindow.h
    lltable.h
    llteleporthistory.h
    llteleporthistorystorage.h
    llterrainpaintmap.h
    lltexturecache.h
    lltexturectrl.h
    lltexturefetch.h
    lltextureinfo.h
    lltextureinfodetails.h
    lltexturestats.h
    lltextureview.h
    llthumbnailctrl.h
    lltinygltfhelper.h
    lltoast.h
    lltoastalertpanel.h
    lltoastgroupnotifypanel.h
    lltoastimpanel.h
    lltoastnotifypanel.h
    lltoastpanel.h
    lltoastscripttextbox.h
    lltoastscriptquestion.h
    lltool.h
    lltoolbarview.h
    lltoolbrush.h
    lltoolcomp.h
    lltooldraganddrop.h
    lltoolface.h
    lltoolfocus.h
    lltoolgrab.h
    lltoolgun.h
    lltoolindividual.h
    lltoolmgr.h
    lltoolmorph.h
    lltoolobjpicker.h
    lltoolpie.h
    lltoolpipette.h
    lltoolplacer.h
    lltoolselect.h
    lltoolselectland.h
    lltoolselectrect.h
    lltracker.h
    lltrackpicker.h
    lltransientdockablefloater.h
    lltransientfloatermgr.h
    lltranslate.h
    lluiconstants.h
    lluiavatar.h
    lluilistener.h
    lluploaddialog.h
    lluploadfloaterobservers.h
    llurl.h
    llurldispatcher.h
    llurldispatcherlistener.h
    llurlfloaterdispatchhandler.h
    llurlhistory.h
    llurllineeditorctrl.h
    llurlwhitelist.h
    llversioninfo.h
    llvvmquery.h
    llviewchildren.h
    llviewerassetstats.h
    llviewerassetstorage.h
    llviewerassettype.h
    llviewerassetupload.h
    llviewerattachmenu.h
    llvieweraudio.h
    llviewercamera.h
    llviewerchat.h
    llviewercontrol.h
    llviewercontrollistener.h
    llviewerdisplay.h
    llviewerdisplayname.h
    llviewerfloaterreg.h
    llviewerfoldertype.h
    llviewergenericmessage.h
    llviewergesture.h
    llviewerhelp.h
    llviewerhome.h
    llviewerinventory.h
    llviewerjoint.h
    llviewerjointattachment.h
    llviewerjointmesh.h
    llviewerjoystick.h
    llviewerinput.h
    llviewerlayer.h
    llviewermedia.h
    llviewermediafocus.h
    llviewermediaobserver.h
    llviewermenu.h
    llviewermenufile.h
    llviewermessage.h
    llviewernetwork.h
    llviewerobject.h
    llviewerobjectlist.h
    llvieweroctree.h
    llviewerparcelaskplay.h
    llviewerparcelmedia.h
    llviewerparcelmediaautoplay.h
    llviewerparcelmgr.h
    llviewerparceloverlay.h
    llviewerpartsim.h
    llviewerpartsource.h
    llviewerprecompiledheaders.h
    llviewerregion.h
    llviewershadermgr.h
    llviewerstats.h
    llviewerstatsrecorder.h
    llviewertexlayer.h
    llviewertexteditor.h
    llviewertexture.h
    llviewertextureanim.h
    llviewertexturelist.h
    llviewerthrottle.h
    llviewerwearable.h
    llviewerwindow.h
    llviewerwindowlistener.h
    llvisualeffect.h
    llvlcomposition.h
    llvlmanager.h
    llvoavatar.h
    llvoavatarself.h
    llvocache.h
    llvograss.h
    llvoicechannel.h
    llvoiceclient.h
    llvoicevisualizer.h
    llvoicewebrtc.h
    llvoinventorylistener.h
    llvopartgroup.h
    llvosky.h
    llvosurfacepatch.h
    llvotree.h
    llvovolume.h
    llvowater.h
    llvowlsky.h
    llwearableitemslist.h
    llwearablelist.h
    llweb.h
    llwebprofile.h
    llwind.h
    llwindowlistener.h
    llwlhandlers.h
    llworld.h
    llworldmap.h
    llworldmapmessage.h
    llworldmipmap.h
    llworldmapview.h
    llxmlrpclistener.h
    llxmlrpctransaction.h
    noise.h
    particleeditor.h
    permissionstracker.h
    pieautohide.h
    piemenu.h
    pieseparator.h
    pieslice.h
    pipeline.h
    rlvactions.h
    rlvcommon.h
    rlvdefines.h
    rlveffects.h
    rlvenvironment.h
    rlvextensions.h
    rlvfloaters.h
    rlvhandler.h
    rlvhelper.h
    rlvinventory.h
    rlvlocks.h
    rlvmodifiers.h
    rlvui.h
    roles_constants.h
    qtoolalign.h
    quickprefs.h
    sanitycheck.h
    streamtitledisplay.h
    utilitybar.h
    wolfalbumart.h
    wolfbirds.h   # [BIRDS 2026-11-02]
    wolfswimbubbles.h   # [SWIM BUBBLES 2026-11-02]
    wolfnaturesounds.h   # [NATURE SOUNDS 2026-11-03]
    wolfsealife.h   # [SEA LIFE 2026-11-03]
    wolfkraken.h    # [KRAKEN 2026-11-17]
    wolfmeteors.h   # [METEOR SHOWERS 2026-11-18]
    wolfadaptivedrawdistance.h   # [ADAPTIVE DRAW DISTANCE 2026-11-18]
    wolfplanesound.h   # [PLANE SOUND 2026-11-15]
    wolfundersea.h   # [UNDERSEA 2026-11-09]
    wolfleaves.h   # [FALLING LEAVES 2026-11-10]
    wolfleavesseason.h   # [FALLING LEAVES 2026-11-10]
    wolfboatrock.h
    wolfflight.h
    wolfflightdeck.h
    wolfupdate.h
    wolfsteam.h
    wolfupdatechannel.h
    wolfupdatemanifest.h
    wolfnaturalwater.h
    wolfcellquadtree.h
    wolfnearbyregions.h
    wolfparcelbitmap.h
    wolfgrid.h
    wolfobjectprops.h
    wolfobjectsweep.h
    wolfprefetch.h                 # [W107 PIPELINE 2026-11-14] cache prefetch hint (the light loops)
    wolffloatermeshupload.h
    wolffloaterlagdetector.h
    wolffloatercompass.h   # [WOLF COMPASS 2026-10-16]
    wolffloaterbugreport.h   # [WOLF BUG REPORT 2026-10-24]
    wolfcrashreport.h   # [CRASH REPORTS 2026-10-28]
    wolflogscrub.h   # [CRASH REPORTS 2026-10-28]
    wolfmemorylog.h   # [W106 MEMLOG 2026-11-13]
    wolffloaterdob.h   # [DOB IN THE VIEWER 2026-10-26]
    wolffloatergreedy.h   # [GREEDY WINDOW 2026-11-10]
    wolfgreedyhud.h   # [W104 FEATFIX 2026-11-11]
    wolfgreedysetup.h   # [GREEDY TABLE HERE 2026-11-11]
    wolfgreedylocal.h   # [GREEDY COMPUTER PLAYER 2026-11-11]
    wolfgreedyrules.h   # [GREEDY COMPUTER PLAYER 2026-11-11]
    wolffloatergames.h   # [WOLF GAMES 2026-12-02]
    wolfgamessetup.h   # [WOLF GAMES 2026-12-02]
    wolfvrpipe.h   # [VR PIPE 2026-11-03]
    wolfvrpipe_video.h   # [VR PIPE 2026-11-03]
    wolfvrdevice.h   # [VR SIMPLE 2026-11-03]
    wolfvrstream.h   # [VR PIPE 2026-11-03]
    wolfvrscreen.h   # [VR BIG SCREEN 2026-11-03]
    wolfvkbridge.h   # [VULKAN BACKEND 2026-11-08]
    wolfvknative.h   # [NATIVE VULKAN 2026-11-26]
    wolfvkretryrule.h   # [W106 VKRETRY 2026-11-13] when an automatic OpenGL switch is retried (pure functions)
    wolfvkscene.h    # [VULKAN BACKEND 2026-11-08]
    wolfvkavatar.h    # [W114-VULKAN S4 2026-11-26]
    wolfvkmirror.h   # [VULKAN BACKEND 2026-11-08]
    wolfvkresources.h   # [VK S6a 2026-11-26]
    wolfvktextures.h   # [VK S6 2026-11-26]
    wolfvkshare.h    # [SHARED IMAGES 2026-11-08]
    wolfvkgbuffer.h  # [VULKAN G-BUFFER 2026-11-08]
    wolfvkbrackettarget.h  # [W114-VULKAN S5 2026-11-26]
    wolfvkshadow.h  # [W114-VULKAN S5 2026-11-26]
    wolfvraudio.h   # [VR AUDIO 2026-11-04]
    wolfvrui.h   # [VR CONTROLS 2026-11-04]
    wolffloatervrstream.h   # [VR PIPE 2026-11-03]
    qrcodegen/qrcodegen.hpp   # [VR PIPE 2026-11-03]
    wolfvr_openh264.h   # [VR OPENH264 2026-11-03]
    wolfvrcodecfetch.h   # [VR OPENH264 2026-11-03]
    wolfvr_yuv.h   # [W111 VIDEO 2026-11-24]
    wolfvr_osh264.h   # [W111 VIDEO 2026-11-24]
    wolfrec_audioenc.h   # [W111 VIDEO 2026-11-24]
    wolfrec_mp4.h   # [W111 VIDEO 2026-11-24]
    wolffloaterinvisallow.h   # [SELECTIVE INVISIBLE MODE 2026-10-30]
    wolfadultcontent.h   # [ADULT CONTENT 2026-10-26]
    wolffloateragecheck.h   # [ADULT CONTENT 2026-10-26]
    wolffloaterchooseavatar.h   # [STARTER AVATARS 2026-10-24]
    wolfspeed.h   # [WOLFSPEED 2026-10-17] Xenon's WolfSpeed
    wolfswim.h   # [WOLF SWIM 2026-10-20] swimming under the water
    wolfdjaudio.h
    wolfmediaaudio.h
    wolfdjcapture.h
    wolfcamerafx.h
    wolffx.h
    wolfdjdesk.h
    wolfdjchatcontrol.h
    wolfdjplayer.h
    wolffloaterdj.h
    wolffloaterdjplaylist.h
    wolffloaterdjshows.h           # [WOLF DJ 2026-10-16]
    wolffloaterweatherreport.h
    wolffloatergraphicshelper.h
    wolfbuilder.h
    wolffloaterbuilder.h
    wolffloaterimportworlds.h
    llfloaterwolfavatars.h
    wolffloaternpc.h   # [WOLFNPC 2026-10-24]
    wolffloaternpcgame.h   # [WOLFNPC ROUND 3 2026-10-24]
    wolffloaternpcmind.h   # [WOLFNPC ROUND 4 2026-10-24]
    wolfnpc.h   # [WOLFNPC 2026-10-24]
    wolfnpcships.h   # [NPC SHIPS 2026-11-01]
    wolffloaterchat.h        # [WOLF CHAT 2026-10-20]
    wolfvoicediag.h          # [2026-10-22]
    wolfimportflow.h
    wolffloaterenvironment.h
    wolfenvironmentstate.h
    wolfenvironmentrender.h
    wolfeepreference.h
    wolfcloudgenus.h
    wolfcloudclearance.h   # [CLOUDS CLEAR OF BUILDS 2026-10-26]
    wolfexposure.h
    wolftkatmosphere.h
    wolftkclouds.h
    wolftkgl.h
    wolffloaterwatchwolf.h
    wolffloaterexperiences.h   # [WolfViewer 2026-10-14]
    wolfexperiencecarousel.h   # [2026-11-21]
    wolfspacesky.h   # [2026-11-21]
    wolffloaterphotoeffects.h
    wolfmeshupload.h
    wolfmiddaysky.h
    wolfscreenshare.h
    wolfaltitudesky.h
    wolffarground.h
    wolffarproxy.h
    wolffarterrain.h
    wolfaurora.h
    wolfweather.h
    wolfspanscreens.h
    wolffloaterairports.h
    wolfsuitcase.h
    wolfinvisible.h
    wolfviewerkey.h
    wolflandsandbox.h
    wolflightning.h
    wolfaimode.h
    wolffloateraimode.h
    wolfspeech.h
    wolfvoicemessage.h
    wolffloaterimtranslate.h
    wolfoceanfft.h
    wolfseastate.h
    wolfwakefield.h
    wolfwaterfield.h
    wolfsunterrain.h
    wolfautoenvironment.h
    wolfregionwolfenvironments.h
    wolfpassingplanes.h
    wolfestateaccess.h
    wolfregionweather.h
    wolfhurricane.h
    wolfframegovernor.h
    wolfsubpixelcull.h
    wolfshadowbatch.h
    wolfstaticshadowbatch.h
    wolfradiostations.h
    wolffloaterradio.h
    wolffloaterroleplay.h
    wolfgame.h
    wolfgamehud.h
    wolfadventure.h                # [WOLF ADVENTURE P1 2026-10-16]
    wolfadventurehud.h             # [WOLF ADVENTURE P1 2026-10-16]
    wolfadventureplay.h            # [WOLF ADVENTURE P4 2026-10-16]
    wolffloateradventuregm.h       # [WOLF ADVENTURE P4 2026-10-16]
    wolffloateradventureteacher.h  # [WOLF ADVENTURE P4 2026-10-16]
    wolffloateradventurestudio.h   # [WOLF ADVENTURE P1 2026-10-16]
    wolftooladventureplace.h   # [WOLF ADVENTURE P3 2026-10-16]
    wolffloatertunnels.h   # [WOLF TUNNELS 2026-10-21]
    wolffloaterskylevels.h # [WOLF SKY LEVELS 2026-11-05]
    wolfterrainlevels.h    # [WOLF SKY LEVELS 2026-11-05]
    wolffloaterseatunnels.h   # [WOLF SEA TUNNEL 2026-10-28]
    wolffloateranimator.h      # [WOLF ANIMATOR 2026-11-05]
    wolffloaterfit.h           # [WOLF ANIMATOR 2026-11-05] ticket 529 rule: tall Wolf windows stay inside the screen
    wolffloaterbuildinggen.h   # [BUILDING GENERATOR 2026-11-01]
    wolffloorplancanvas.h      # [FLOORPLAN 2026-12-19]
    wolfpicture.h              # [PICTURE 2026-11-22]
    wolffloaterplanebuilder.h   # [PLANE BUILDER 2026-11-01]
    wolffloatershipbuilder.h   # [SHIP BUILDER 2026-10-29]
    wolffloaterraildepartures.h # [RAIL BRAIN 2026-11-20]
    wolffloatertrainbuilder.h   # [TRAIN BUILDER 2026-11-14]
    wolfdryvolumes.h   # [WOLF SEA TUNNEL 2026-10-28]
    wolfadventurestudioutil.h  # [WOLF ADVENTURE AUDIT 2026-10-17]
    wolffloateradventureguide.h # [WOLF ADVENTURE AUDIT 2026-10-17]
    wolfwavezones.h
    wolfweatherhaze.h
    wolfweatherprofile.h
    wolfweathersound.h
    wolfsoundeffects.h   # [SOUND EFFECTS 2026-11-06]
    wolffloatersoundeffects.h   # [SOUND EFFECTS 2026-11-06]
    wolffloatervulkan.h   # [VULKAN BACKEND 2026-11-08]
    wolffloaterrecorder.h   # [W111 VIDEO 2026-11-24]
    wolffloatermachinima.h
    wolfmachinima.h
    wolfrecorder.h   # [W111 VIDEO 2026-11-24]
    wolfrecordprivacy.h   # [RECORDING PRIVACY 2026-11-25]
    wolfimsync.h          # [WOLF IM SYNC 2026-12-14]
    wolfsecretstore.h     # Encrypted secret storage (gSecAPIHandler) for API keys & OAuth tokens
    wolfskis.h   # [SKIS 2026-11-06]
    wolfskihud.h   # [SKIS 2026-11-06]
    wolffloaterskis.h   # [SKIS 2026-11-06]
    wolffloaterhuds.h   # [HUDS BUTTON 2026-11-10]
    wolffloatertutorials.h   # [TUTORIALS 2026-11-13] ticket 847
    wolffloaterweatherprops.h   # [WEATHER PROPS 2026-11-13] ticket 847
    wolffloaterregiongroups.h   # [REGION GROUPS 2026-12-16] ticket 1384
    wolfweatherprops.h   # [WEATHER PROPS 2026-11-13] ticket 847
    wolfregiongroups.h   # [REGION GROUPS 2026-12-16] ticket 1384
    wolfoutfitlock.h     # [T964 2026-11-21] ticket 964 Lock What I'm Wearing
    wolfai.h
    wolfpaint.h  # [LOOK 2026-10-20] the painting kit of the Upload Model and Create with AI windows
    wolfairports.h
    wolflslcomplete.h
    wolfterraingrass.h
    wolfterraintrees.h
    wolfterrainpaint.h
    wolfterrainmeshexport.h
    wolfterrainlayers.h
    wolfcave.h
    wolfcavelights.h
    wolfdigprogress.h
    wolfburrow.h
    wolfterraformmath.h   # [WOLF TERRAFORM 2026-10-23] pure maths (tests/wolfterraformmath_test.cpp)
    wolfterrainwriter.h
    wolfterraincap.h
    wolfterraincapmath.h   # [WOLF TERRAFORM 2026-10-23 Phase 3] pure batching (tests/wolfterraincapmath_test.cpp)
    wolfterraform.h
    wolffloaterterraform.h
    wolffloaterlifts.h
    wolffloatercoasters.h
    wolffloatertrack.h
    wolfroadsmath.h
    wolfroadsgen.h
    wolffloaterroads.h
    wolfsnowtracks.h
    wolffloaterfishing.h
    wolffishingoverlay.h
    wolfsurfcurl.h
    wolfmapglobe.h
    wolfmaplive.h
    wolfmapchart.h
    wolfmapoverlays.h
    wolfdrive.h
    wolfborder.h   # [BORDER GUARD 2026-10-16]
    wolfloadingnotice.h   # [WOLF VISITOR SEES 2026-10-18]
    wolfdashboard.h
    wolfair.h
    wolfhelm.h
    wolfhelmhud.h
    wolfstarbase.h
    wolfstarfold.h
    wolfstarfolddeck.h
    wolftraincab.h
    wolfhudkit.h
    wolfhudkitmap.h
    wolfhudscale.h
    wolfvehiclerez.h
    wolffloaterdrivecontrols.h
    VertexCache.h
    VorbisFramework.h
    NACLantispam.h
    NACLfloaterexploresounds.h
    )

# <FS:TJ> Keep Vivox only for OpenSim viewers
if (OPENSIM)
    list(APPEND viewer_HEADER_FILES
        llvoicevivox.h
        )
endif ()
# </FS:TJ>

  list(APPEND viewer_SOURCE_FILES llperfstats.cpp)
  list(APPEND viewer_HEADER_FILES llperfstats.h)

# <FS:Ansariel> Group GLTF files into their subfolders
set(viewer_GLTF_HEADER_FILES
    gltf/asset.h
    gltf/accessor.h
    gltf/buffer_util.h
    gltf/primitive.h
    gltf/animation.h
    gltf/llgltfloader.h
    )

source_group("Header Files\\GLTF" FILES ${viewer_GLTF_HEADER_FILES})
list(APPEND viewer_HEADER_FILES ${viewer_GLTF_HEADER_FILES})
# </FS:Ansariel> Group GLTF files into their subfolders

if (USE_BUGSPLAT)
    list(APPEND viewer_SOURCE_FILES
                bugsplatattributes.cpp
        )
    list(APPEND viewer_HEADER_FILES
                bugsplatattributes.h
        )
endif (USE_BUGSPLAT)

# <FS:Ansariel> Flickr / Discord keys and fsversionvalues headers are generated in here
include_directories( ${CMAKE_CURRENT_BINARY_DIR} )

# <exodus>
# Generate the flickr keys header.
configure_file(
    ${CMAKE_CURRENT_SOURCE_DIR}/exoflickrkeys.h.in
    ${CMAKE_CURRENT_BINARY_DIR}/exoflickrkeys.h
    @ONLY
)
list(APPEND viewer_HEADER_FILES ${CMAKE_CURRENT_BINARY_DIR}/exoflickrkeys.h)
# </exodus>

#<FS:LO> Discord rich presence
configure_file(
    ${CMAKE_CURRENT_SOURCE_DIR}/fsdiscordkey.h.in
    ${CMAKE_CURRENT_BINARY_DIR}/fsdiscordkey.h
    @ONLY
)
list(APPEND viewer_HEADER_FILES ${CMAKE_CURRENT_BINARY_DIR}/fsdiscordkey.h)
LIST(APPEND viewer_HEADER_FILES fsfloaterdiscord.h fsdiscordconnect.h)
LIST(APPEND viewer_SOURCE_FILES fsfloaterdiscord.cpp fsdiscordconnect.cpp)
#</FS:LO>

# <FS:TS> Generate the version information header file.
configure_file(
    ${CMAKE_CURRENT_SOURCE_DIR}/fsversionvalues.h.in
    ${CMAKE_CURRENT_BINARY_DIR}/fsversionvalues.h
    @ONLY
)
list(APPEND viewer_HEADER_FILES ${CMAKE_CURRENT_BINARY_DIR}/fsversionvalues.h)
# </FS:TS>

source_group("CMake Rules" FILES ViewerInstall.cmake)

#build_data.json creation moved to viewer_manifest.py MAINT-6413
# the viewer_version.txt file created here is for passing to viewer_manifest and autobuild
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/viewer_version.txt"
           "${VIEWER_SHORT_VERSION}.${VIEWER_VERSION_REVISION}\n")

set_source_files_properties(
   llversioninfo.cpp tests/llversioninfo_test.cpp
   PROPERTIES
# <FS:TS> The next line causes a full rebuild of the entire newview
#         directory every time the Mercurial revision number changes.
#         Instead of doing that, we use the configure tool to build
#         fsversionstrings.h with the right numbers in it.
#   COMPILE_DEFINITIONS "${VIEWER_CHANNEL_VERSION_DEFINES}" # see BuildVersion.cmake
   )

if (DARWIN)
  LIST(APPEND viewer_SOURCE_FILES llappviewermacosx.cpp)
  LIST(APPEND viewer_SOURCE_FILES llappviewermacosx-objc.mm)
  LIST(APPEND viewer_SOURCE_FILES llappviewermacosx-objc.h)
  LIST(APPEND viewer_SOURCE_FILES llfilepicker_mac.mm)
  LIST(APPEND viewer_HEADER_FILES llfilepicker_mac.h)
  LIST(APPEND viewer_SOURCE_FILES llvelopack.cpp)
  LIST(APPEND viewer_HEADER_FILES llvelopack.h)

  set_source_files_properties(
    llappviewermacosx-objc.mm
    PROPERTIES
    SKIP_PRECOMPILE_HEADERS TRUE
  )

  set_source_files_properties(
    llfilepicker_mac.mm
    PROPERTIES
    SKIP_PRECOMPILE_HEADERS TRUE
  )

  # [WOLF DJ 2026-10-04] mic (AudioQueue) + other programs' sound (ScreenCaptureKit, macOS 13+).
  LIST(APPEND viewer_SOURCE_FILES wolfdjcapture_mac.mm)
  set_source_files_properties(
    wolfdjcapture_mac.mm
    PROPERTIES
    SKIP_PRECOMPILE_HEADERS TRUE
  )

  # [W111 VIDEO 2026-11-24] the video recorder's macOS encoders: VideoToolbox H.264, AudioToolbox AAC
  LIST(APPEND viewer_SOURCE_FILES wolfvr_vth264.mm wolfrec_audioenc_at.mm)
  set_source_files_properties(
    wolfvr_vth264.mm wolfrec_audioenc_at.mm
    PROPERTIES
    SKIP_PRECOMPILE_HEADERS TRUE
  )

  # This should be compiled with the viewer.
  LIST(APPEND viewer_SOURCE_FILES llappdelegate-objc.mm)
  set_source_files_properties(
    llappdelegate-objc.mm
    PROPERTIES
    SKIP_PRECOMPILE_HEADERS TRUE
    COMPILE_DEFINITIONS "${VIEWER_CHANNEL_VERSION_DEFINES}"
    # BugsplatMac is a module, imported with @import. That language feature
    # demands these -f switches.
    # Xcode 10.2 requires that Objective-C++ headers declare nullability of
    # pointer variables. As of 2019-06-26, the BugsplatMac version we're using
    # does not yet do so in its own header files. This -W flag prevents fatal
    # warnings.
    COMPILE_FLAGS "-fmodules -fcxx-modules -Wno-nullability-completeness"
    )

# [FS] Growl libs
  LIST(APPEND viewer_SOURCE_FILES
        growlmanager.cpp
        growlnotifierwin.cpp
        )

  LIST(APPEND viewer_HEADER_FILES
         growlmanager.h
         growlnotifierwin.h
         )
# [FS]

  # Add resource files to the project.
  set(viewer_RESOURCE_FILES
    firestorm_icon.icns
    Info-WolfViewer.plist
    WolfViewer.xib
    # CMake doesn't seem to support Xcode language variants well just yet
    English.lproj/InfoPlist.strings
    English.lproj/language.txt
    German.lproj/language.txt
    Japanese.lproj/language.txt
    Korean.lproj/language.txt
    )

  SOURCE_GROUP("Resources" FILES ${viewer_RESOURCE_FILES})
  list(APPEND viewer_SOURCE_FILES ${viewer_RESOURCE_FILES})
endif (DARWIN)

if (LINUX)
    LIST(APPEND viewer_SOURCE_FILES llappviewerlinux.cpp)
    LIST(APPEND viewer_SOURCE_FILES wolfdjcapture_linux.cpp)   # [WOLF DJ 2026-10-04/]
    set_source_files_properties(
      llappviewerlinux.cpp
      PROPERTIES
# <FS:TS> The next line causes a full rebuild of the entire newview
#         directory every time the Mercurial revision number changes.
#         Instead of doing that, we use the configure tool to build
#         fsversionstrings.h with the right numbers in it.
#      COMPILE_DEFINITIONS "${VIEWER_CHANNEL_VERSION_DEFINES}"
      )
# [FS] Growl support
    LIST(APPEND viewer_HEADER_FILES desktopnotifierlinux.h growlmanager.h)
    LIST(APPEND viewer_SOURCE_FILES desktopnotifierlinux.cpp growlmanager.cpp)
# [FS] Growl support

    SET(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -Wl,--as-needed")


    # <FS:ND> Enable user to create a ctags database via using -DND_CTAGS=On
    if( ND_CTAGS )
      message( "Will generate ctags database during compilation" )
      set_source_files_properties( TAGS PROPERTIES GENERATED true)
      add_custom_command ( OUTPUT TAGS COMMAND ctags --extra=+q --fields=+aiS --c++-kinds=+p -e --recurse=yes .
                           WORKING_DIRECTORY ${CMAKE_SOURCE_DIR} )
      list(APPEND viewer_SOURCE_FILES TAGS )
    endif( ND_CTAGS )
    # </FS:ND>

    # <FS:ND> Get rid of memory limit exceeded for -fvar-tracking-assignments.
    if (NOT CMAKE_CXX_COMPILER MATCHES ".*clang")
      SET_SOURCE_FILES_PROPERTIES(llviewermenu.cpp PROPERTIES COMPILE_FLAGS -fno-var-tracking-assignments)
    endif()
    # </FS:ND>

    # Replace the icons with the appropriate ones for the channel
    # ('test' is the default)
    set(ICON_PATH "private")
    string(TOLOWER ${VIEWER_CHANNEL} channel_lower)
    if(channel_lower MATCHES "release")
        set(ICON_PATH "release")
    elseif(channel_lower MATCHES "beta")
        set(ICON_PATH "beta")
    elseif(channel_lower MATCHES "project")
        set(ICON_PATH "project")
    endif()

    if (OPENSIM)
        set(ICON_PATH "${ICON_PATH}-os")
    endif (OPENSIM)

    message(STATUS "Copying icons for ${ICON_PATH}")
    execute_process(
      COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/icons/${ICON_PATH}/firestorm_256.bmp"
        "${CMAKE_CURRENT_SOURCE_DIR}/res-sdl/firestorm_icon.BMP"
      )
endif (LINUX)

if (WINDOWS)

    list(APPEND viewer_SOURCE_FILES
         growlmanager.cpp
         growlnotifierwin.cpp
         llappviewerwin32.cpp
         wolfdjcapture_win.cpp
         wolfvr_mfh264.cpp   # [W111 VIDEO 2026-11-24] Media Foundation H.264 (hardware / software MFT)
         wolfrec_audioenc_mf.cpp   # [W111 VIDEO 2026-11-24] Media Foundation AAC encoder
         llvelopack.cpp
         llwindebug.cpp
         )
    set_source_files_properties(
      llappviewerwin32.cpp
      llvelopack.cpp
      PROPERTIES
      COMPILE_DEFINITIONS "${VIEWER_CHANNEL_VERSION_DEFINES}"
      )

    set_source_files_properties( llappviewer.cpp llviewermenu.cpp PROPERTIES COMPILE_FLAGS /bigobj )

    list(APPEND viewer_HEADER_FILES
         llappviewerwin32.h
         llvelopack.h
         llwindebug.h
# [FS] Growl libs
         growlmanager.h
         growlnotifierwin.h
# [FS]
         )

    # Replace the icons with the appropriate ones for the channel
    # ('test' is the default)
    set(ICON_PATH "private")
    #set(VIEWER_MACOSX_PHASE "d") # <FS:Ansariel> Moved to OSX section
    string(TOLOWER ${VIEWER_CHANNEL} channel_lower)
    if(channel_lower MATCHES "release")
        set(ICON_PATH "release")
        #set(VIEWER_MACOSX_PHASE "f") # <FS:Ansariel> Moved to OSX section
    elseif(channel_lower MATCHES "beta")
        set(ICON_PATH "beta")
        #set(VIEWER_MACOSX_PHASE "b") # <FS:Ansariel> Moved to OSX section
    elseif(channel_lower MATCHES "project")
        set(ICON_PATH "project")
        #set(VIEWER_MACOSX_PHASE "a") # <FS:Ansariel> Moved to OSX section
    endif()

    # <FS:Ansariel> FIRE-24335: Use different icon for OpenSim version
    if (OPENSIM)
        set(ICON_PATH "${ICON_PATH}-os")
    endif (OPENSIM)
    # <FS:Ansariel>

    message(STATUS "Copying icons for ${ICON_PATH}")
    execute_process(
      COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/icons/${ICON_PATH}/firestorm_icon.ico"
        "${CMAKE_CURRENT_SOURCE_DIR}/res/firestorm_icon.ico"
      )
    execute_process(
      COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/icons/${ICON_PATH}/firestorm_256.BMP"
        "${CMAKE_CURRENT_SOURCE_DIR}/res/firestorm_icon.BMP"
      )
    execute_process(
      COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/icons/${ICON_PATH}/firestorm_256.BMP"
        "${CMAKE_CURRENT_SOURCE_DIR}/res-sdl/firestorm_icon.BMP"
      )

    # Add resource files to the project.
    # viewerRes.rc is the only buildable file, but
    # the rest are all dependencies of it.
    set(viewer_RESOURCE_FILES
        res/arrow.cur
        res/arrowcop.cur
        res/arrowcopmulti.cur
        res/arrowdrag.cur
        res/circleandline.cur
        res/llarrow.cur
        res/llarrowdrag.cur
        res/llarrowdragmulti.cur
        res/llarrowlocked.cur
        res/llgrablocked.cur
        res/llno.cur
        res/llnolocked.cur
        res/lltoolcamera.cur
        res/lltoolcreate.cur
        res/lltoolfocus.cur
        res/lltoolgrab.cur
        res/lltoolland.cur
        res/lltoolpan.cur
        res/lltoolpathfinding.cur
        res/lltoolpathfindingpathend.cur
        res/lltoolpathfindingpathendadd.cur
        res/lltoolpathfindingpathstart.cur
        res/lltoolpathfindingpathstartadd.cur
        res/lltoolpipette.cur
        res/lltoolrotate.cur
        res/lltoolscale.cur
        res/lltooltranslate.cur
        res/lltoolzoomin.cur
        res/lltoolzoomout.cur
        res/firestorm_icon.BMP
        res/firestorm_icon.ico
        res-sdl/firestorm_icon.BMP
        res/ll_icon_small.ico
        res/resource.h
        res/toolpickobject.cur
        res/toolpickobject2.cur
        res/toolpickobject3.cur
        res/toolpipette.cur
        res/toolbuy.cur
        res/toolopen.cur
        res/toolsit.cur
        res/toolbuy-legacy.cur
        res/toolopen-legacy.cur
        res/toolsit-legacy.cur
        res/toolpay-legacy.cur
        )

    set_source_files_properties(${viewer_RESOURCE_FILES}
                                PROPERTIES HEADER_FILE_ONLY TRUE)

    configure_file( ${CMAKE_CURRENT_SOURCE_DIR}/res/viewerRes.rc
                    ${CMAKE_CURRENT_BINARY_DIR}/viewerRes.rc
                    )
    set(viewer_RESOURCE_FILES
        ${CMAKE_CURRENT_BINARY_DIR}/viewerRes.rc
        ${viewer_RESOURCE_FILES}
        )

    set_source_files_properties(${CMAKE_CURRENT_BINARY_DIR}/viewerRes.rc
      PROPERTIES COMPILE_FLAGS "-I${CMAKE_CURRENT_SOURCE_DIR}/res"
      )

    SOURCE_GROUP("Resource Files" FILES ${viewer_RESOURCE_FILES})

    list(APPEND viewer_SOURCE_FILES ${viewer_RESOURCE_FILES})

    find_library(INTEL_MEMOPS_LIBRARY
                 NAMES ll_intel_memops
                 PATHS
                 optimized ${ARCH_PREBUILT_DIRS_RELEASE}
                 debug ${ARCH_PREBUILT_DIRS_DEBUG}
                 )
    mark_as_advanced(INTEL_MEMOPS_LIBRARY)


    if (INTEL_MEMOPS_LIBRARY)
      add_library( ll::intel_memops INTERFACE IMPORTED )
      target_link_libraries( ll::intel_memops ${INTEL_MEMOPS_LIBRARY} )
    endif (INTEL_MEMOPS_LIBRARY)

    # <FS:Ansariel> Apply correct manifests to both 32 and 64 bit versions
    #if (ADDRESS_SIZE EQUAL 64)
        # We deliberately omit this from the 32bit build because it declares that
        # the viewer is compatible with Windows 10; we need that to properly detect
        # the Windows version, but doing so causes systems with certain HD video
        # cards to fail because Windows 10 does not support them.  Leaving this out
        # causes those systems to run in a Windows 8 compatibility mode, which works.
    #    LIST(APPEND viewer_SOURCE_FILES windows.manifest)
    #endif (ADDRESS_SIZE EQUAL 64)
    if (ADDRESS_SIZE EQUAL 64)
        LIST(APPEND viewer_SOURCE_FILES ${CMAKE_CURRENT_SOURCE_DIR}/../tools/manifests/compatibility.manifest)
    else (ADDRESS_SIZE EQUAL 64)
        LIST(APPEND viewer_SOURCE_FILES ${CMAKE_CURRENT_SOURCE_DIR}/../tools/manifests/legacy.manifest)
    endif (ADDRESS_SIZE EQUAL 64)
    # </FS:Ansariel>

endif (WINDOWS)

# Add the xui files. This is handy for searching for xui elements
# from within the IDE.
file(GLOB_RECURSE viewer_XUI_FILES LIST_DIRECTORIES FALSE
    ${CMAKE_CURRENT_SOURCE_DIR}/skins/*.xml)
source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR}/skins PREFIX "XUI Files" FILES ${viewer_XUI_FILES})
set_source_files_properties(${viewer_XUI_FILES}
                            PROPERTIES HEADER_FILE_ONLY TRUE)
list(APPEND viewer_SOURCE_FILES ${viewer_XUI_FILES})

# Add the shader sources
file(GLOB_RECURSE viewer_SHADER_FILES LIST_DIRECTORIES FALSE
    ${CMAKE_CURRENT_SOURCE_DIR}/app_settings/shaders/*.glsl)
source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR}/app_settings/shaders PREFIX "Shaders" FILES ${viewer_SHADER_FILES})
set_source_files_properties(${viewer_SHADER_FILES}
                            PROPERTIES HEADER_FILE_ONLY TRUE)
list(APPEND viewer_SOURCE_FILES ${viewer_SHADER_FILES})


set(viewer_APPSETTINGS_FILES
    app_settings/anim.ini
    app_settings/autoreplace.xml
    app_settings/client_list_v2.xml
    app_settings/wolf_stars.txt
    app_settings/wolf_constellations.txt
    app_settings/wolf_midday_sky.xml
    app_settings/cloud.xml
    app_settings/cmd_line.xml
    app_settings/commands.xml
    app_settings/emoji_groups.xml
    app_settings/foldertypes.xml
    app_settings/graphic_preset_controls.xml
    app_settings/grass.xml
    app_settings/grids.xml
    app_settings/growl_notifications.xml
    app_settings/ignorable_dialogs.xml
    app_settings/key_bindings.xml
    app_settings/keywords.ini
    app_settings/keywords_lsl_default.xml
    app_settings/logcontrol.xml
    app_settings/posestand.xml
    app_settings/quick_preferences.xml
    app_settings/scriptlibrary_aa.xml
    app_settings/scriptlibrary_ossl.xml
    app_settings/scriptlibrary_preproc.xml
    app_settings/settings_firestorm.xml
    app_settings/settings_hybrid.xml
    app_settings/settings_modern.xml
    app_settings/settings_phoenix.xml
    app_settings/settings_v3.xml
    app_settings/settings_text.xml
    app_settings/settings.xml
    app_settings/settings_crash_behavior.xml
    app_settings/settings_files.xml
    app_settings/settings_per_account.xml
    app_settings/std_bump.ini
    #app_settings/toolbars.xml  FS:AO moved to skins
    app_settings/trees.xml
    app_settings/viewerart.xml
    app_settings/message.xml
    ${CMAKE_SOURCE_DIR}/../scripts/messages/message_template.msg
    packages-info.txt
    featuretable.txt
    featuretable_mac.txt
    featuretable_linux.txt
    )
    
if (WINDOWS)
  LIST(APPEND viewer_APPSETTINGS_FILES app_settings/growl_notifications.xml)
endif (WINDOWS)

source_group("App Settings" FILES ${viewer_APPSETTINGS_FILES})

set_source_files_properties(${viewer_APPSETTINGS_FILES}
                            PROPERTIES HEADER_FILE_ONLY TRUE)

list(APPEND viewer_SOURCE_FILES ${viewer_APPSETTINGS_FILES})

set(viewer_CHARACTER_FILES
    character/attentions.xml
    character/attentionsN.xml
    character/avatar_lad.xml
    character/avatar_skeleton.xml
    character/genepool.xml
    )

source_group("Character File" FILES ${viewer_CHARACTER_FILES})

set_source_files_properties(${viewer_CHARACTER_FILES}
                            PROPERTIES HEADER_FILE_ONLY TRUE)
list(APPEND viewer_SOURCE_FILES ${viewer_CHARACTER_FILES})

# <FS:Ansariel> Add Firestorm folders
file(GLOB viewer_FONT_FILES fonts/*.xml)
source_group("Fonts" FILES ${viewer_FONT_FILES})
set_source_files_properties(${viewer_FONT_FILES}
                            PROPERTIES HEADER_FILE_ONLY TRUE)
list(APPEND viewer_SOURCE_FILES ${viewer_FONT_FILES})

file(GLOB viewer_FS_RESOURCES fs_resources/*)
source_group("Firestorm Resources" FILES ${viewer_FS_RESOURCES})
set_source_files_properties(${viewer_FS_RESOURCES}
                            PROPERTIES HEADER_FILE_ONLY TRUE)
list(APPEND viewer_SOURCE_FILES ${viewer_FS_RESOURCES})

file(GLOB viewer_PY_SCRIPTS *.py)
source_group("Python Scripts" FILES ${viewer_PY_SCRIPTS})
set_source_files_properties(${viewer_PY_SCRIPTS}
                            PROPERTIES HEADER_FILE_ONLY TRUE)
list(APPEND viewer_SOURCE_FILES ${viewer_PY_SCRIPTS})
# </FS:Ansariel>

# <FS:AR> Add Poser Presets
file(GLOB viewer_POSER_PRESET_FILES poses/hand_presets/*.xml)
source_group("Poser Presets" FILES ${viewer_POSER_PRESET_FILES})
set_source_files_properties(${viewer_POSER_PRESET_FILES}
                            PROPERTIES HEADER_FILE_ONLY TRUE)
list(APPEND viewer_SOURCE_FILES ${viewer_POSER_PRESET_FILES})
# </FS:AR> Poser presets

if (WINDOWS)
  file(GLOB viewer_INSTALLER_FILES installers/windows/*.nsi)

  source_group("Installer Files" FILES ${viewer_INSTALLER_FILES})

  set_source_files_properties(${viewer_INSTALLER_FILES}
                              PROPERTIES HEADER_FILE_ONLY TRUE)

  list(APPEND viewer_SOURCE_FILES ${viewer_INSTALLER_FILES})
endif (WINDOWS)

if( DEFINED LLSTARTUP_COMPILE_FLAGS )
   # progress view disables/enables icons based on available packages
   set_source_files_properties(llprogressview.cpp PROPERTIES COMPILE_FLAGS "${LLSTARTUP_COMPILE_FLAGS}")

   set_source_files_properties(llstartup.cpp PROPERTIES COMPILE_FLAGS "${LLSTARTUP_COMPILE_FLAGS}")
  # <FS:Ansariel> Output device selection
  set_source_files_properties(llfloaterpreference.cpp PROPERTIES COMPILE_FLAGS "${LLSTARTUP_COMPILE_FLAGS}")
  # </FS:Ansariel>
endif()

list(APPEND viewer_SOURCE_FILES ${viewer_HEADER_FILES})

add_executable(${VIEWER_BINARY_NAME}
    WIN32
    MACOSX_BUNDLE
    ${viewer_SOURCE_FILES}
    )

option(WOLF_STEAM_BUILD "Build WolfViewer for distribution via Steam / SteamPipe" OFF)
set(WOLF_STEAM_APPID "0" CACHE STRING "Optional compiled-in Steam AppID")
if (WOLF_STEAM_BUILD)
  target_compile_definitions(${VIEWER_BINARY_NAME} PRIVATE WOLF_STEAM_BUILD=1)
endif ()
if (WOLF_STEAM_APPID MATCHES "^[1-9][0-9]*$")
  target_compile_definitions(${VIEWER_BINARY_NAME} PRIVATE WOLF_STEAM_APPID=${WOLF_STEAM_APPID})
endif ()

# GCC 16.2's interprocedural array-bounds analysis reports virtual destructor
# calls as overrunning unrelated base-class allocations in these sources:
# LLViewerAssetRequest/LLAssetRequest (llviewerassetstorage.cpp:169, 390) and
# ParticleScriptCreationCallback/LLInventoryCallback (particleeditor.cpp:562).
# Limit the compiler workaround to those translation units.
if (CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_CXX_COMPILER_VERSION VERSION_GREATER_EQUAL 16)
  set_source_files_properties(llviewerassetstorage.cpp particleeditor.cpp
    PROPERTIES COMPILE_OPTIONS "-Wno-array-bounds")
endif ()

# <WolfViewer 2026-11-08> Every shader program variant is compiled and linked with glslangValidator before
# the viewer binary builds (indra/cmake/ShaderCheck.cmake, scripts/shader_check.py): a shader that will not
# build fails here, not in a resident's viewer (ticket 643).
check_shaders(${VIEWER_BINARY_NAME})
wolfvk_compile_shaders(${VIEWER_BINARY_NAME})   # [VULKAN BACKEND 2026-11-08/] app_settings/shaders/spv

# add package files
file(GLOB EVENT_HOST_SCRIPT_GLOB_LIST
     ${CMAKE_CURRENT_SOURCE_DIR}/../viewer_components/*.py)
list(APPEND EVENT_HOST_SCRIPTS ${EVENT_HOST_SCRIPT_GLOB_LIST})

set(PACKAGE ON CACHE BOOL
    "Add a package target that builds an installer package.")

if(USE_PRECOMPILED_HEADERS)
  target_precompile_headers( ${VIEWER_BINARY_NAME} PRIVATE llviewerprecompiledheaders.h )
endif(USE_PRECOMPILED_HEADERS)
# [VR PIPE 2026-11-03] These include no viewer headers: Boost.Asio must see winsock2.h before windows.h (the viewer's
# precompiled header pulls windows.h in first), and the vendored QR library is plain C++.
set_source_files_properties(wolfvrpipe.cpp wolfvrpipe_video.cpp wolfvrdevice.cpp qrcodegen/qrcodegen.cpp
    wolfvr_openh264.cpp wolfvrcodecfetch.cpp
    PROPERTIES SKIP_PRECOMPILE_HEADERS TRUE)
# [W111 VIDEO 2026-11-24] the video recorder's encoders and MP4 writer include no viewer headers either (windows.h /
# Media Foundation headers must come in their own order, and the standalone test compiles them as they are)
set_source_files_properties(wolfvr_yuv.cpp wolfrec_audioenc.cpp wolfrec_mp4.cpp
    PROPERTIES SKIP_PRECOMPILE_HEADERS TRUE)
if (WINDOWS)
  set_source_files_properties(wolfvr_mfh264.cpp wolfrec_audioenc_mf.cpp PROPERTIES SKIP_PRECOMPILE_HEADERS TRUE)
endif ()

# [VR OPENH264 2026-11-03] bzip2 1.0.8 (vendored unmodified, bzip2/SOURCES.md) unpacks Cisco's OpenH264 download.
# It is C that is not valid C++ (void* assignments, "register"), so it is its own static library compiled as C: the
# directory-wide /TP (compile everything as C++) and the warnings-as-errors switches are taken off this target
# only, and its warnings are silenced (third-party code, not ours to change).
add_library(wolfvr_bzip2 STATIC
    bzip2/blocksort.c bzip2/bzlib.c bzip2/compress.c bzip2/crctable.c bzip2/decompress.c bzip2/huffman.c
    bzip2/randtable.c)
get_target_property(WOLFVR_BZIP2_OPTIONS wolfvr_bzip2 COMPILE_OPTIONS)
if (WOLFVR_BZIP2_OPTIONS)
  list(REMOVE_ITEM WOLFVR_BZIP2_OPTIONS /TP /WX -Werror)
  set_target_properties(wolfvr_bzip2 PROPERTIES COMPILE_OPTIONS "${WOLFVR_BZIP2_OPTIONS}")
endif ()
set_target_properties(wolfvr_bzip2 PROPERTIES LINKER_LANGUAGE C)
if (WINDOWS)
  target_compile_options(wolfvr_bzip2 PRIVATE /TC /W0)
else ()
  target_compile_options(wolfvr_bzip2 PRIVATE -w)
endif ()

if (OPENSIM)
  set(ND_VIEWER_FLAVOR "oss")
else (OPENSIM)
  set(ND_VIEWER_FLAVOR "hvk")
endif (OPENSIM)

if (WINDOWS)
    set_target_properties(${VIEWER_BINARY_NAME}
        PROPERTIES
        # *TODO -reenable this once we get server usage sorted out
        LINK_FLAGS "/debug /NODEFAULTLIB:LIBCMT /SUBSYSTEM:WINDOWS /LARGEADDRESSAWARE /NOEXP /NOIMPLIB"
        LINK_FLAGS_DEBUG "/NODEFAULTLIB:\"LIBCMT;LIBCMTD;MSVCRT\" /INCREMENTAL:NO /LARGEADDRESSAWARE /NOEXP /NOIMPLIB"
        LINK_FLAGS_RELEASE "/FORCE:MULTIPLE /MAP\"secondlife-bin.MAP\" /OPT:REF /LARGEADDRESSAWARE /NOEXP /NOIMPLIB"
        )
    target_compile_options(${VIEWER_BINARY_NAME} PRIVATE /bigobj)

    # If adding a file to viewer_manifest.py in the WindowsManifest.construct() method, be sure to add the dependency
    # here.
    # *NOTE:Mani - This is a crappy hack to have important dependencies for the viewer_manifest copy action
    # be met. I'm looking forward to a source-code split-up project next year that will address this kind of thing.
    # In the meantime, if you have any ideas on how to easily maintain one list, either here or in viewer_manifest.py
    # and have the build deps get tracked *please* tell me about it.
    # nat: https://cmake.org/cmake/help/v3.14/command/file.html
    # "For example, the code
    # file(STRINGS myfile.txt myfile)
    # stores a list in the variable myfile in which each item is a line from the input file."
    # And of course it's straightforward to read a text file in Python.

    set(COPY_INPUT_DEPENDENCIES
      # The following commented dependencies are determined variably at build time. Can't do this here.
      app_settings/message.xml
      ${CMAKE_SOURCE_DIR}/../scripts/messages/message_template.msg
      #${SHARED_LIB_STAGING_DIR}/openjp2.dll # <FS:Ansariel> Only copy OpenJPEG dll if needed
      ${SHARED_LIB_STAGING_DIR}/llwebrtc.dll
      #${SHARED_LIB_STAGING_DIR}/${LL_INTDIR}/libsndfile-1.dll
      # <FS:TJ> Keep Vivox only for OpenSim viewers
      #${SHARED_LIB_STAGING_DIR}/${LL_INTDIR}/SLVoice.exe
      #${SHARED_LIB_STAGING_DIR}/${LL_INTDIR}/vivoxoal.dll
      # </FS:TJ>
      ${AUTOBUILD_INSTALL_DIR}/ca-bundle.crt
      ${CMAKE_CURRENT_SOURCE_DIR}/licenses-win32.txt
      ${CMAKE_CURRENT_SOURCE_DIR}/featuretable.txt
      ${viewer_APPSETTINGS_FILES}
      ${ARCH_PREBUILT_DIRS_RELEASE}/growl.dll
      ${SHARED_LIB_STAGING_DIR}/glod.dll # <FS:Beq> Restore GLOD build dependencies
      SLPlugin
      media_plugin_cef
      media_plugin_libvlc
      #media_plugin_example # <FS:Ansariel> Don't package example plugin
      )

    # <FS:Ansariel> Only copy OpenJPEG dll if needed
    if (NOT USE_KDU)
        list(APPEND COPY_INPUT_DEPENDENCIES
            ${SHARED_LIB_STAGING_DIR}/openjp2.dll
            )
    endif (NOT USE_KDU)
    # </FS:Ansariel>

    # <FS:TJ> Keep Vivox only for OpenSim viewers
    if (OPENSIM)
        if (ADDRESS_SIZE EQUAL 64)
           list(APPEND COPY_INPUT_DEPENDENCIES
                   ${SHARED_LIB_STAGING_DIR}/vivoxsdk_x64.dll
                   ${SHARED_LIB_STAGING_DIR}/ortp_x64.dll
                   )
        else (ADDRESS_SIZE EQUAL 64)
           list(APPEND COPY_INPUT_DEPENDENCIES
                   ${SHARED_LIB_STAGING_DIR}/vivoxsdk.dll
                   ${SHARED_LIB_STAGING_DIR}/ortp.dll
                   )
        endif (ADDRESS_SIZE EQUAL 64)
    endif ()
    # </FS:TJ>

    if (TARGET ll::discord_sdk)
        list(APPEND COPY_INPUT_DEPENDENCIES
             ${SHARED_LIB_STAGING_DIR}/discord_partner_sdk.dll
             )
    endif ()

    if (TARGET ll::fmodstudio)
      list(APPEND COPY_INPUT_DEPENDENCIES
           ${SHARED_LIB_STAGING_DIR}/fmod.dll
           #${SHARED_LIB_STAGING_DIR}/fmodL.dll # <FS:Ansariel> Doesn't exist
          )
    endif ()

    if (TARGET ll::openal)
      list(APPEND COPY_INPUT_DEPENDENCIES
           ${SHARED_LIB_STAGING_DIR}/OpenAL32.dll
           ${SHARED_LIB_STAGING_DIR}/alut.dll
          )
    endif ()

    if (DEFINED WOLFVK_STAMP)
      list(APPEND COPY_INPUT_DEPENDENCIES "${WOLFVK_STAMP}")
    endif ()

    add_custom_command(
      OUTPUT  ${CMAKE_CFG_INTDIR}/copy_touched.bat
      COMMAND ${PYTHON_EXECUTABLE}
      ARGS
        ${CMAKE_CURRENT_SOURCE_DIR}/viewer_manifest.py
        --actions=copy
        --arch=${ARCH}
        --artwork=${ARTWORK_DIR}
        "--bugsplat=${BUGSPLAT_DB}"
        "--discord=${USE_DISCORD}"
        "--fmodstudio=${USE_FMODSTUDIO}"
        "--openal=${USE_OPENAL}"
        "--tracy=${USE_TRACY}"
        "--avx2=${USE_AVX2_OPTIMIZATION}"
        --build=${CMAKE_CURRENT_BINARY_DIR}
        --buildtype=$<CONFIG>
        "--channel=${VIEWER_CHANNEL}"
        --configuration=${CMAKE_CFG_INTDIR}
        --dest=${CMAKE_CURRENT_BINARY_DIR}/$<IF:$<BOOL:${LL_GENERATOR_IS_MULTI_CONFIG}>,$<CONFIG>,>
        --grid=${GRID}
        --source=${CMAKE_CURRENT_SOURCE_DIR}
        --touch=${CMAKE_CURRENT_BINARY_DIR}/$<IF:$<BOOL:${LL_GENERATOR_IS_MULTI_CONFIG}>,$<CONFIG>,>/copy_touched.bat
        --versionfile=${CMAKE_CURRENT_BINARY_DIR}/viewer_version.txt
        --viewer_flavor=${ND_VIEWER_FLAVOR}
      DEPENDS
        ${CMAKE_CURRENT_SOURCE_DIR}/viewer_manifest.py
        stage_third_party_libs
        llwebrtc
        ${COPY_INPUT_DEPENDENCIES}
      COMMENT "Performing viewer_manifest copy"
      )

    add_custom_target(copy_w_viewer_manifest ALL DEPENDS ${CMAKE_CFG_INTDIR}/copy_touched.bat)

    add_dependencies(${VIEWER_BINARY_NAME} stage_third_party_libs llcommon llwebrtc copy_w_viewer_manifest)

    # Useful for remote debugging or profiling if set to target a shared drive. for example, brad sets it to "dist/secondlife" to deploy under
    # the build tree (and then I share that directory) or "f:/dist/secondlife" to deploy to a network mounted drive (although this can be slow).
    # this will also create an "unpacked" tarball at build-<platform>/newview/unpacked_<platform>_7_1_11_<build num>.tar
    set(LOCAL_DIST_DIR "" CACHE PATH "Path for 'local' unpacked copy of viewer distribution to be deployed to.")
    set(product SecondLife-${ARCH}-${VIEWER_SHORT_VERSION}.${VIEWER_VERSION_REVISION})
    if(IS_DIRECTORY ${LOCAL_DIST_DIR})
        add_custom_command(
            OUTPUT  ${LOCAL_DIST_DIR}/.${product}.copy_touched
            COMMAND ${PYTHON_EXECUTABLE}
            ARGS
            ${CMAKE_CURRENT_SOURCE_DIR}/viewer_manifest.py
            "--actions=\"copy package unpacked\""
            --arch=${ARCH}
            --artwork=${ARTWORK_DIR}
            "--bugsplat=${BUGSPLAT_DB}"
            "--discord=${USE_DISCORD}"
            "--fmodstudio=${USE_FMODSTUDIO}"
            "--openal=${USE_OPENAL}"
            "--tracy=${USE_TRACY}"
            "--avx2=${USE_AVX2_OPTIMIZATION}"
            --build=${CMAKE_CURRENT_BINARY_DIR}
            --buildtype=$<IF:$<BOOL:${LL_GENERATOR_IS_MULTI_CONFIG}>,$<CONFIG>,${CMAKE_BUILD_TYPE}>
            "--channel=${VIEWER_CHANNEL}"
            --configuration=$<CONFIG>
            --dest=${LOCAL_DIST_DIR}
            --grid=${GRID}
            --source=${CMAKE_CURRENT_SOURCE_DIR}
            --versionfile=${CMAKE_CURRENT_BINARY_DIR}/viewer_version.txt
            --touch=${LOCAL_DIST_DIR}/.${product}.copy_touched
            --viewer_flavor=${ND_VIEWER_FLAVOR}
            DEPENDS
            ${CMAKE_CURRENT_SOURCE_DIR}/viewer_manifest.py
            stage_third_party_libs
            llwebrtc
            ${CMAKE_CURRENT_BINARY_DIR}/viewer_version.txt
            ${COPY_INPUT_DEPENDENCIES}
            ${VIEWER_BINARY_NAME}
            COMMENT "Performing viewer_manifest local dist copy"
            )

        add_custom_target(copy_local_dist_viewer_manifest ALL DEPENDS ${LOCAL_DIST_DIR}/.${product}.copy_touched)
    elseif (NOT LOCAL_DIST_DIR STREQUAL "")
        message(FATAL_ERROR "LOCAL_DIST_DIR ${LOCAL_DIST_DIR} specified but is not valid target directory to copy viewer distribution into.  Please create the directory and try again")
    endif ()  # IS_DIRECTORY ${LOCAL_DIST_DIR}

    if (EXISTS ${CMAKE_SOURCE_DIR}/copy_win_scripts)
      add_dependencies(${VIEWER_BINARY_NAME} copy_win_scripts)
    endif (EXISTS ${CMAKE_SOURCE_DIR}/copy_win_scripts)

    add_dependencies(${VIEWER_BINARY_NAME} SLPlugin)

    # sets the 'working directory' for debugging from visual studio.
    # Condition for version can be moved to requirements once build agents will be updated (see TOOL-3865)
    if (NOT UNATTENDED)
        set_property(
          TARGET ${VIEWER_BINARY_NAME}
          PROPERTY VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
          )
    endif (NOT UNATTENDED)

    if (PACKAGE)
      add_custom_command(
        OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/${CMAKE_CFG_INTDIR}/event_host.tar.xz
        COMMAND ${PYTHON_EXECUTABLE}
        ARGS
          ${CMAKE_CURRENT_SOURCE_DIR}/event_host_manifest.py
          ${CMAKE_CURRENT_SOURCE_DIR}/..
          ${CMAKE_CURRENT_BINARY_DIR}
          ${CMAKE_CFG_INTDIR}
        DEPENDS
          lleventhost
          ${EVENT_HOST_SCRIPTS}
          ${CMAKE_CURRENT_SOURCE_DIR}/event_host_manifest.py
        )

      add_custom_command(
        OUTPUT ${CMAKE_CFG_INTDIR}/touched.bat
        COMMAND ${PYTHON_EXECUTABLE}
        ARGS
              ${CMAKE_CURRENT_SOURCE_DIR}/viewer_manifest.py
              --arch=${ARCH}
              --artwork=${ARTWORK_DIR}
              "--bugsplat=${BUGSPLAT_DB}"
              "--discord=${USE_DISCORD}"
              "--fmodstudio=${USE_FMODSTUDIO}"
              "--openal=${USE_OPENAL}"
              "--tracy=${USE_TRACY}"
              "--velopack=${USE_VELOPACK}"
              "--avx2=${USE_AVX2_OPTIMIZATION}"
              --build=${CMAKE_CURRENT_BINARY_DIR}
              --buildtype=$<CONFIG>
              "--channel=${VIEWER_CHANNEL}"
              --configuration=${CMAKE_CFG_INTDIR}
              --dest=${CMAKE_CURRENT_BINARY_DIR}/$<IF:$<BOOL:${LL_GENERATOR_IS_MULTI_CONFIG}>,$<CONFIG>,>
              --grid=${GRID}
              --source=${CMAKE_CURRENT_SOURCE_DIR}
              --touch=${CMAKE_CURRENT_BINARY_DIR}/$<IF:$<BOOL:${LL_GENERATOR_IS_MULTI_CONFIG}>,$<CONFIG>,>/touched.bat
              --versionfile=${CMAKE_CURRENT_BINARY_DIR}/viewer_version.txt
          --viewer_flavor=${ND_VIEWER_FLAVOR}
        DEPENDS
            ${VIEWER_BINARY_NAME}
            ${CMAKE_CURRENT_SOURCE_DIR}/viewer_manifest.py
            ${CMAKE_CURRENT_BINARY_DIR}/viewer_version.txt
            ${COPY_INPUT_DEPENDENCIES}
        )

      add_custom_target(llpackage ALL DEPENDS
              ${CMAKE_CFG_INTDIR}/touched.bat
        )
        # temporarily disable packaging of event_host until hg subrepos get
        # sorted out on the parabuild cluster...
        #${CMAKE_CURRENT_BINARY_DIR}/${CMAKE_CFG_INTDIR}/event_host.tar.xz)

    endif (PACKAGE)
elseif (DARWIN)
    set_target_properties(${VIEWER_BINARY_NAME}
        PROPERTIES
        RESOURCE WolfViewer.xib
        LINK_FLAGS_RELEASE "${LINK_FLAGS_RELEASE} -Xlinker -dead_strip"
        )
    if(HAVOK)
      set_target_properties(${VIEWER_BINARY_NAME}
          PROPERTIES
          # arch specific flags for universal builds: https://stackoverflow.com/a/77942065
          XCODE_ATTRIBUTE_OTHER_CFLAGS[arch=x86_64]  "$(inherited) -DLLPHYSICSEXTENSIONS_USE_FULL -DLL_HAVOK=1"
          XCODE_ATTRIBUTE_OTHER_CFLAGS[arch=arm64]   "$(inherited) -DLLPHYSICSEXTENSIONS_USE_STUB"
          # only generate the .MAP file for llphysicsextensions_tpv on x86_64
          XCODE_ATTRIBUTE_OTHER_LDFLAGS[arch=x86_64] "$(inherited) -L${CMAKE_CURRENT_BINARY_DIR}/llphysicsextensions/$<IF:$<BOOL:${LL_GENERATOR_IS_MULTI_CONFIG}>,$<CONFIG>,${CMAKE_CFG_INTDIR}>/ -lllphysicsextensions  -Xlinker -map -Xlinker ${CMAKE_CURRENT_BINARY_DIR}/${VIEWER_BINARY_NAME}.MAP"
          XCODE_ATTRIBUTE_OTHER_LDFLAGS[arch=arm64]  "$(inherited) -L${CMAKE_BINARY_DIR}/llphysicsextensionsos/$<IF:$<BOOL:${LL_GENERATOR_IS_MULTI_CONFIG}>,$<CONFIG>,${CMAKE_CFG_INTDIR}>/ -lllphysicsextensionsos"
          )
      add_dependencies(${VIEWER_BINARY_NAME} llphysicsextensionsos)
    elseif(HAVOK_TPV)
      set_target_properties(${VIEWER_BINARY_NAME}
          PROPERTIES
          # arch specific flags for universal builds: https://stackoverflow.com/a/77942065
          XCODE_ATTRIBUTE_OTHER_CFLAGS[arch=x86_64]  "$(inherited) -DLLPHYSICSEXTENSIONS_USE_FULL -DLL_HAVOK=1"
          XCODE_ATTRIBUTE_OTHER_CFLAGS[arch=arm64]   "$(inherited) -DLLPHYSICSEXTENSIONS_USE_STUB"
          # only generate the .MAP file for llphysicsextensions_tpv on x86_64
          XCODE_ATTRIBUTE_OTHER_LDFLAGS[arch=x86_64] "$(inherited) -L${ARCH_PREBUILT_DIRS}/ -lllphysicsextensions_tpv"
          XCODE_ATTRIBUTE_OTHER_LDFLAGS[arch=arm64]  "$(inherited) -L${CMAKE_BINARY_DIR}/llphysicsextensionsos/$<IF:$<BOOL:${LL_GENERATOR_IS_MULTI_CONFIG}>,$<CONFIG>,${CMAKE_CFG_INTDIR}>/ -lllphysicsextensionsos"
          )
      add_dependencies(${VIEWER_BINARY_NAME} llphysicsextensionsos)
    else()
      target_link_libraries(${VIEWER_BINARY_NAME} llphysicsextensionsos)
    endif()
else (WINDOWS)
        # Linux
    set_target_properties(${VIEWER_BINARY_NAME}
        PROPERTIES
        LINK_FLAGS_RELEASE "${LINK_FLAGS_RELEASE} -Wl,--Map=${VIEWER_BINARY_NAME}.MAP"
        )
endif (WINDOWS)

# *NOTE: - this list is very sensitive to ordering, test carefully on all
# platforms if you change the relative order of the entries here.
# In particular, cmake 2.6.4 (when building with linux/makefile generators)
# appears to sometimes de-duplicate redundantly listed dependencies improperly.
# To work around this, higher level modules should be listed before the modules
# that they depend upon. -brad
#
# *NOTE:  On mixing system shared libraries and updated static archives.
# We use a number of libraries that have an existence as system libraries,
# internal-use libraries and applications libraries.  The most-referenced
# one of these being libz where you can find four or more versions in play
# at once.  On Linux, libz can be found at link and run time via a number
# of paths:
#
#      => -lfreetype
#        => libz.so.1 (on install machine, not build)
#      => -lSDL
#        => libz.so.1 (on install machine, not build)
#      => -lgdk-x11-2.0
#        => libz.so.1
#      => -lz
#
# We generally want the newest version of the library to provide all symbol
# resolution.  To that end, when using static archives, the *_PRELOAD_ARCHIVES
# variables, PNG_PRELOAD_ARCHIVES and ZLIBNG_PRELOAD_ARCHIVES, get the archives
# dumped into the target binary and runtime lookup will find the most
# modern version.

# [WOLF DJ 2026-10-04] wolfdjcapture_win.cpp: ActivateAudioInterfaceAsync is in mmdevapi.
# wolfdjcapture_mac.mm: ScreenCaptureKit is weak-linked (absent before macOS 12.3; used from 13).
if (WINDOWS)
  target_link_libraries(${VIEWER_BINARY_NAME} mmdevapi)
  # [W111 VIDEO 2026-11-24] wolfvr_mfh264.cpp / wolfrec_audioenc_mf.cpp: MFStartup, MFTEnumEx, MFCreate* are in
  # mfplat; the MF_MT_* / MFVideoFormat_* / MFT_CATEGORY_* GUIDs in mfuuid (Microsoft's pages for those functions
  # and attributes: "Library: Mfplat.lib" / "Mfuuid.lib"). CODECAPI_* GUIDs come from codecapi.h (__uuidof).
  target_link_libraries(${VIEWER_BINARY_NAME} mfplat mfuuid)
endif ()
target_link_libraries(${VIEWER_BINARY_NAME} wolfvr_bzip2)   # [VR OPENH264 2026-11-03]
if (DARWIN)
  target_link_libraries(${VIEWER_BINARY_NAME} "-weak_framework ScreenCaptureKit" "-framework CoreMedia")
  # [W111 VIDEO 2026-11-24] wolfvr_vth264.mm (VideoToolbox, CoreVideo, CoreFoundation), wolfrec_audioenc_at.mm
  # (AudioToolbox)
  target_link_libraries(${VIEWER_BINARY_NAME} "-framework VideoToolbox" "-framework CoreVideo"
                        "-framework AudioToolbox" "-framework CoreFoundation" "-framework Security")
endif ()

target_link_libraries(${VIEWER_BINARY_NAME}
        llaudio
        llcharacter
        llimage
        llinventory
        llmessage
        llplugin
        llprimitive
        llrender
        llui
        llfilesystem
        llwindow
        llxml
        llmath
        llcorehttp
        llcommon
        llmeshoptimizer
        llwebrtc
        lllogin
        llprimitive
        llappearance
        ${LLPHYSICSEXTENSIONS_LIBRARIES}
        ll::bugsplat
        ll::ndof
        ll::tracy
        ll::openxr
        fs::glod # <FS:Beq/> restore GLOD dependencies
        fs::discord # <FS:Ansariel> Discord  support
        )

if (USE_DISCORD)
   target_link_libraries(${VIEWER_BINARY_NAME} ll::discord_sdk )
endif ()

if (TARGET ll::velopack)
   target_link_libraries(${VIEWER_BINARY_NAME} ll::velopack )
endif ()

if( TARGET ll::intel_memops )
   target_link_libraries(${VIEWER_BINARY_NAME} ll::intel_memops )
endif()

if (USE_BUGSPLAT)
  target_link_libraries(${VIEWER_BINARY_NAME}
    ${BUGSPLAT_LIBRARIES}
    )
endif (USE_BUGSPLAT)

# <FS:Ansariel> Growl support
if (WINDOWS OR DARWIN)
    target_link_libraries(${VIEWER_BINARY_NAME} fs::growl)
endif (WINDOWS OR DARWIN)
# </FS:Ansariel>

if( TARGET ll::nvapi )
   target_link_libraries(${VIEWER_BINARY_NAME} ll::nvapi )
endif()

if ( TARGET llconvexdecomposition )
    target_link_libraries(${VIEWER_BINARY_NAME} llconvexdecomposition )
endif ()

if (LINUX)
    # <FS:Zi> put these additional libraries in the viewer build target here as it didn't
    # work to put them in via their cmake/* files
    target_link_libraries(${VIEWER_BINARY_NAME}
        "dl"
        # <FS:Zi> I wish I knew how to make this cleaner, this looks like a mess
        ll::vorbis
        ${GIO_LIBRARIES}
    )
endif (LINUX)

set(ARTWORK_DIR ${CMAKE_CURRENT_SOURCE_DIR} CACHE PATH
    "Path to artwork files.")

# <FS:Ansariel> Don't copy fonts into the source folder!
#message("Copying fonts")
#file(GLOB FONT_FILE_GLOB_LIST
#  "${AUTOBUILD_INSTALL_DIR}/fonts/*"
#)
#file(COPY ${FONT_FILE_GLOB_LIST} DESTINATION "${CMAKE_CURRENT_SOURCE_DIR}/fonts")
# </FS:Ansariel>

# <FS:Ansariel> Don't copy emoji characters into source folder
# Copy over the Emoji/shortcodes mapping XML files (and create dependency
# if they are changed, CMake will run again and copy over new versions)
#message("Copying Emoji/shortcode mappings")
#set(emoji_mapping_src_folder ${AUTOBUILD_INSTALL_DIR}/xui)
#set(emoji_mapping_dst_folder ${CMAKE_CURRENT_SOURCE_DIR}/skins/default/xui)
#
## Note Turkey is missing from this set (not available in Emoji package yet)
#set(country_codes "da;de;en;es;fr;it;ja;pl;pt;ru;zh")
#foreach(elem ${country_codes})
#   set(emoji_mapping_src_file
#      "${emoji_mapping_src_folder}/${elem}/emoji_characters.xml")
#   set(emoji_mapping_dst_file
#      "${emoji_mapping_dst_folder}/${elem}/emoji_characters.xml")
#   configure_file(${emoji_mapping_src_file} ${emoji_mapping_dst_file} COPYONLY)
#endforeach()
# </FS:Ansariel>

if (LINUX)
  set(product WolfViewer-${ARCH}-${VIEWER_SHORT_VERSION}.${VIEWER_VERSION_REVISION})

  # These are the generated targets that are copied to package/
  set(COPY_INPUT_DEPENDENCIES
    ${VIEWER_BINARY_NAME}
    SLPlugin
    media_plugin_cef
    media_plugin_gstreamer10
    llcommon
    linux-crash-logger
    )
  if (DEFINED WOLFVK_STAMP)
    list(APPEND COPY_INPUT_DEPENDENCIES "${WOLFVK_STAMP}")
  endif ()

  add_dependencies(${VIEWER_BINARY_NAME} SLPlugin media_plugin_gstreamer10 media_plugin_cef linux-crash-logger)
  
  add_custom_command(
      OUTPUT ${product}.tar.xz
      COMMAND ${PYTHON_EXECUTABLE}
      ARGS
        ${CMAKE_CURRENT_SOURCE_DIR}/viewer_manifest.py
        --arch=${ARCH}
        --artwork=${ARTWORK_DIR}
        "--bugsplat=${BUGSPLAT_DB}"
        "--discord=${USE_DISCORD}"
        "--fmodstudio=${USE_FMODSTUDIO}"
        "--openal=${USE_OPENAL}"
        "--tracy=${USE_TRACY}"
        "--avx2=${USE_AVX2_OPTIMIZATION}"        
        --build=${CMAKE_CURRENT_BINARY_DIR}
        --buildtype=${CMAKE_BUILD_TYPE}
        "--channel=${VIEWER_CHANNEL}"
        --configuration=${CMAKE_CFG_INTDIR}
        --dest=${CMAKE_CURRENT_BINARY_DIR}/packaged
        --grid=${GRID}
        --source=${CMAKE_CURRENT_SOURCE_DIR}
        --touch=${CMAKE_CURRENT_BINARY_DIR}/${CMAKE_CFG_INTDIR}/.${product}.touched
        --versionfile=${CMAKE_CURRENT_BINARY_DIR}/viewer_version.txt
        --viewer_flavor=${ND_VIEWER_FLAVOR}
      DEPENDS
        ${CMAKE_CURRENT_SOURCE_DIR}/viewer_manifest.py
        ${COPY_INPUT_DEPENDENCIES}
      )

  add_custom_command(
    OUTPUT  ${CMAKE_CURRENT_BINARY_DIR}/${CMAKE_CFG_INTDIR}/.${product}.copy_touched
    COMMAND ${PYTHON_EXECUTABLE}
    ARGS
      ${CMAKE_CURRENT_SOURCE_DIR}/viewer_manifest.py
      --actions=copy
      --arch=${ARCH}
      --artwork=${ARTWORK_DIR}
      "--bugsplat=${BUGSPLAT_DB}"
      "--discord=${USE_DISCORD}"
      "--fmodstudio=${USE_FMODSTUDIO}"
      "--openal=${USE_OPENAL}"
      "--tracy=${USE_TRACY}"
      "--avx2=${USE_AVX2_OPTIMIZATION}"      
      --build=${CMAKE_CURRENT_BINARY_DIR}
      --buildtype=${CMAKE_BUILD_TYPE}
      "--channel=${VIEWER_CHANNEL}"
      --configuration=${CMAKE_CFG_INTDIR}
      --dest=${CMAKE_CURRENT_BINARY_DIR}/packaged
      --grid=${GRID}
      --source=${CMAKE_CURRENT_SOURCE_DIR}
      --versionfile=${CMAKE_CURRENT_BINARY_DIR}/viewer_version.txt
      --viewer_flavor=${ND_VIEWER_FLAVOR}
    DEPENDS
      ${CMAKE_CURRENT_SOURCE_DIR}/viewer_manifest.py
      ${COPY_INPUT_DEPENDENCIES}
    COMMENT "Performing viewer_manifest copy"
    )

  add_custom_target(copy_l_viewer_manifest ALL DEPENDS ${CMAKE_CURRENT_BINARY_DIR}/${CMAKE_CFG_INTDIR}/.${product}.copy_touched)

  if (PACKAGE)
    add_custom_target(llpackage ALL DEPENDS ${product}.tar.xz)
    # Make sure we don't run two instances of viewer_manifest.py at the same time.
    add_dependencies(llpackage copy_l_viewer_manifest)
    check_message_template(llpackage)
  endif (PACKAGE)
endif (LINUX)

if (DARWIN)
    # <FS:Ansariel> Moved from Windows section
    set(VIEWER_MACOSX_PHASE "d")
    string(TOLOWER ${VIEWER_CHANNEL} channel_lower)
    if(channel_lower MATCHES "release")
        set(VIEWER_MACOSX_PHASE "f")
    elseif(channel_lower MATCHES "beta")
        set(VIEWER_MACOSX_PHASE "b")
    elseif(channel_lower MATCHES "project")
        set(VIEWER_MACOSX_PHASE "a")
    endif()
    # </FS:Ansariel>

  # These all get set with PROPERTIES. It's not that the property names are
  # magically known to CMake -- it's that these names are referenced in the
  # Info-SecondLife.plist file in the configure_file() directive below.
  # [2026-09-19] The bundle, its executable and its identifier carry the product's name. The
  # inner executable name is what viewer_manifest.py strips and signs (dst_path_of("WolfViewer")).
  set(product "WolfViewer")
  set(MACOSX_EXECUTABLE_NAME "WolfViewer")
  set(MACOSX_BUNDLE_INFO_STRING "WolfViewer")
  set(MACOSX_BUNDLE_ICON_FILE "firestorm_icon.icns")
  set(MACOSX_BUNDLE_GUI_IDENTIFIER "com.wolf-grid.wolfviewer")
  set(MACOSX_BUNDLE_LONG_VERSION_STRING "${VIEWER_CHANNEL} ${VIEWER_SHORT_VERSION}.${VIEWER_VERSION_REVISION}")
  set(MACOSX_BUNDLE_BUNDLE_NAME "WolfViewer")
  set(MACOSX_BUNDLE_SHORT_VERSION_STRING "${VIEWER_SHORT_VERSION}.${VIEWER_VERSION_REVISION}")
  set(MACOSX_BUNDLE_BUNDLE_VERSION "${VIEWER_SHORT_VERSION}${VIEWER_MACOSX_PHASE}${VIEWER_REVISION}")
  set(MACOSX_BUNDLE_COPYRIGHT "Copyright 2026 IntelligentWolf Ltd. Based on Firestorm, Copyright 2010-2026 The Phoenix Firestorm Project, Inc.")
  set(MACOSX_BUNDLE_NSMAIN_NIB_FILE "WolfViewer.nib")
  set(MACOSX_BUNDLE_NSPRINCIPAL_CLASS "LLApplication")

  # https://blog.kitware.com/upcoming-in-cmake-2-8-12-osx-rpath-support/
  set(CMAKE_MACOSX_RPATH 1)

  set_target_properties(
    ${VIEWER_BINARY_NAME}
    PROPERTIES
    OUTPUT_NAME "${product}"
    # From Contents/MacOS/SecondLife, look in Contents/Frameworks
    BUILD_WITH_INSTALL_RPATH 1
    INSTALL_RPATH "@executable_path/../Frameworks"
    MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/Info-WolfViewer.plist"
    XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "${MACOSX_BUNDLE_GUI_IDENTIFIER}"
    )

  set(VIEWER_APP_BUNDLE "${CMAKE_CURRENT_BINARY_DIR}/$<IF:$<BOOL:${LL_GENERATOR_IS_MULTI_CONFIG}>,$<CONFIG>,>/${product}.app")
  set(VIEWER_APP_EXE "${VIEWER_APP_BUNDLE}/Contents/MacOS/${product}")
  set(VIEWER_APP_DSYM "${VIEWER_APP_EXE}.dSYM")
  set(VIEWER_APP_XCARCHIVE "${VIEWER_APP_BUNDLE}/../${product}.xcarchive.zip")

  configure_file(
     "${CMAKE_CURRENT_SOURCE_DIR}/Info-WolfViewer.plist"
     "${VIEWER_APP_BUNDLE}/Contents/Info.plist"
    )

  add_custom_command(
    TARGET ${VIEWER_BINARY_NAME} POST_BUILD
    COMMAND ${PYTHON_EXECUTABLE}
    ARGS
      ${CMAKE_CURRENT_SOURCE_DIR}/viewer_manifest.py
      --actions=copy
      --arch=${ARCH}
      --artwork=${ARTWORK_DIR}
      "--bugsplat=${BUGSPLAT_DB}"
      "--discord=${USE_DISCORD}"
      "--fmodstudio=${USE_FMODSTUDIO}"
      "--openal=${USE_OPENAL}"
      "--tracy=${USE_TRACY}"
      "--avx2=${USE_AVX2_OPTIMIZATION}"      
      --build=${CMAKE_CURRENT_BINARY_DIR}
      --buildtype=$<CONFIG>
      --bundleid=${MACOSX_BUNDLE_GUI_IDENTIFIER}
      "--channel=${VIEWER_CHANNEL}"
      --configuration=${CMAKE_CFG_INTDIR}
      --dest=${VIEWER_APP_BUNDLE}
      --grid=${GRID}
      --source=${CMAKE_CURRENT_SOURCE_DIR}
      --versionfile=${CMAKE_CURRENT_BINARY_DIR}/viewer_version.txt
      --viewer_flavor=${ND_VIEWER_FLAVOR}
    )

  add_dependencies(${VIEWER_BINARY_NAME} SLPlugin media_plugin_libvlc media_plugin_cef)

  if (ENABLE_SIGNING)
      set(SIGNING_SETTING "--signature=${SIGNING_IDENTITY}")
  else (ENABLE_SIGNING)
      set(SIGNING_SETTING "")
  endif (ENABLE_SIGNING)

  if (PACKAGE)
      add_custom_target(llpackage ALL DEPENDS ${VIEWER_BINARY_NAME})
      if (TARGET wolfvk_shaders)
        add_dependencies(llpackage wolfvk_shaders)
      endif ()

      add_custom_command(
        TARGET llpackage POST_BUILD
        COMMAND ${PYTHON_EXECUTABLE}
        ARGS
          ${CMAKE_CURRENT_SOURCE_DIR}/viewer_manifest.py
          --arch=${ARCH}
          --artwork=${ARTWORK_DIR}
          "--bugsplat=${BUGSPLAT_DB}"
          --bundleid=${MACOSX_BUNDLE_GUI_IDENTIFIER}
          "--discord=${USE_DISCORD}"
          "--fmodstudio=${USE_FMODSTUDIO}"
          "--openal=${USE_OPENAL}"
          "--tracy=${USE_TRACY}"
          "--avx2=${USE_AVX2_OPTIMIZATION}"          
          --build=${CMAKE_CURRENT_BINARY_DIR}
          --buildtype=${CMAKE_BUILD_TYPE}
          "--channel=${VIEWER_CHANNEL}"
          --configuration=${CMAKE_CFG_INTDIR}
          --dest=${VIEWER_APP_BUNDLE}
          --grid=${GRID}
          --source=${CMAKE_CURRENT_SOURCE_DIR}
          --touch=${CMAKE_CURRENT_BINARY_DIR}/$<IF:$<BOOL:${LL_GENERATOR_IS_MULTI_CONFIG}>,$<CONFIG>,>/.${product}.bat
          --versionfile=${CMAKE_CURRENT_BINARY_DIR}/viewer_version.txt
          --viewer_flavor=${ND_VIEWER_FLAVOR}
          ${SIGNING_SETTING}
      )
  endif (PACKAGE)
endif (DARWIN)

if (INSTALL)
  include(${CMAKE_CURRENT_SOURCE_DIR}/ViewerInstall.cmake)
endif (INSTALL)

if (PACKAGE AND (RELEASE_CRASH_REPORTING OR NON_RELEASE_CRASH_REPORTING) AND VIEWER_SYMBOL_FILE)
  if (USE_BUGSPLAT)
    # BugSplat symbol-file generation
    if (WINDOWS)
      #<FS:ND> Comment this out, we do our own symbol package which also includes the exe and build_data.json 
      # set(VIEWER_APP_SYMBOLS_ARCHIVE "${SYMBOLS_STAGING_DIR}.sym.tar.xz")
      # set_target_properties( ${VIEWER_BINARY_NAME} PROPERTIES PDB_OUTPUT_DIRECTORY "${SYMBOLS_STAGING_DIR}")

      # # Just pack up a tarball containing only the .pdb files for the
      # # executables.
      # add_custom_command(OUTPUT "${VIEWER_APP_SYMBOLS_ARCHIVE}"
        # COMMAND "tar"
        # ARGS
          # "cJf"
          # "${VIEWER_CHANNEL}.sym.tar.xz"
          # "${VIEWER_CHANNEL}"
        # DEPENDS "${VIEWER_BINARY_NAME}" llwebrtc
        # WORKING_DIRECTORY "${SYMBOLS_STAGING_DIR}/.."
        # COMMENT "Packing viewer PDBs into ${VIEWER_APP_SYMBOLS_ARCHIVE}"
        # )
      # add_custom_target(generate_symbols DEPENDS "${VIEWER_APP_SYMBOLS_ARCHIVE}")
      # add_dependencies(generate_symbols ${VIEWER_BINARY_NAME} llwebrtc)

    endif (WINDOWS)
    if (DARWIN)
      # Have to run dsymutil first, then pack up the resulting .dSYM directory
      add_custom_command(OUTPUT "${VIEWER_APP_DSYM}"
        COMMAND "dsymutil"
        ARGS
          ${VIEWER_APP_EXE}
        COMMENT "Generating ${VIEWER_APP_DSYM}"
        )
      add_custom_target(dsym_generate DEPENDS "${VIEWER_APP_DSYM}")
      add_dependencies(dsym_generate ${VIEWER_BINARY_NAME})
      add_custom_command(OUTPUT "${VIEWER_SYMBOL_FILE}"
        # See above comments about "tar ...j"
        COMMAND "tar"
        ARGS
          "cjf"
          "${VIEWER_SYMBOL_FILE}"
          "-C"
          "${VIEWER_APP_DSYM}/.."
          "${product}.dSYM"
        DEPENDS "${VIEWER_APP_DSYM}"
        COMMENT "Packing dSYM into ${VIEWER_SYMBOL_FILE}"
        )
      add_custom_target(dsym_tarball DEPENDS "${VIEWER_SYMBOL_FILE}")
      add_dependencies(dsym_tarball dsym_generate)
      add_custom_command(OUTPUT "${VIEWER_APP_XCARCHIVE}"
        COMMAND "zip"
        ARGS
          "-r"
          "${VIEWER_APP_XCARCHIVE}"
          "."
        WORKING_DIRECTORY "${VIEWER_APP_DSYM}/.."
        DEPENDS "${VIEWER_APP_DSYM}"
        COMMENT "Generating xcarchive.zip for upload to BugSplat"
        )
      add_custom_target(dsym_xcarchive DEPENDS "${VIEWER_APP_XCARCHIVE}")
      add_dependencies(dsym_xcarchive dsym_generate)
      # Have to create a stamp file, and depend on it, to force CMake to run
      # the cleanup step.
      add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/dsym.stamp"
        COMMAND rm -rf "${VIEWER_APP_DSYM}"
        COMMAND touch "${CMAKE_CURRENT_BINARY_DIR}/dsym.stamp"
        DEPENDS "${VIEWER_SYMBOL_FILE}" "${VIEWER_APP_XCARCHIVE}"
        COMMENT "Cleaning up dSYM"
        )
      add_custom_target(generate_symbols DEPENDS
        "${VIEWER_APP_DSYM}"
        "${VIEWER_SYMBOL_FILE}"
        "${VIEWER_APP_XCARCHIVE}"
        "${CMAKE_CURRENT_BINARY_DIR}/dsym.stamp"
        )
      add_dependencies(generate_symbols dsym_tarball dsym_xcarchive)
    endif (DARWIN)
    if (LINUX)
      # TBD
    endif (LINUX)
  endif (USE_BUGSPLAT)

  if (DARWIN) #Linux/Windows generates symbols via viewer_manifest.py/fs_viewer_manifest.py
    # for both Bugsplat and Breakpad
    add_dependencies(llpackage generate_symbols)
  endif()
endif ()

if (LL_TESTS)
  # To add a viewer unit test, just add the test .cpp file below
  # This creates a separate test project per file listed.
  include(LLAddBuildTest)
  SET(viewer_TEST_SOURCE_FILES
    llagentaccess.cpp
    lldateutil.cpp
#    llmediadataclient.cpp
    lllogininstance.cpp
#    llremoteparcelrequest.cpp
    llviewerhelputil.cpp
    llversioninfo.cpp
#    llvocache.cpp
    llworldmap.cpp
    llworldmipmap.cpp
  )

  set_source_files_properties(
    llworldmap.cpp
    llworldmipmap.cpp
    PROPERTIES
    LL_TEST_ADDITIONAL_SOURCE_FILES
    tests/llviewertexture_stub.cpp
    #llviewertexturelist.cpp
  )

#  set_source_files_properties(
#    llvocache.cpp
#    PROPERTIES
#    LL_TEST_ADDITIONAL_SOURCE_FILES ../llmessage/lldatapacker.cpp
#    LL_TEST_ADDITIONAL_PROJECTS "llprimitive"
#  )

  set(test_libs
          llcommon
          llfilesystem
          llxml
          llmessage
          llcharacter
          llui
          lllogin
          llplugin
          llappearance
    )

  set_source_files_properties(
    llworldmap.cpp
    llworldmipmap.cpp
    PROPERTIES
    LL_TEST_ADDITIONAL_SOURCE_FILES 
    tests/llviewertexture_stub.cpp
    #llviewertexturelist.cpp
  )

  set_source_files_properties(
    llmediadataclient.cpp
    PROPERTIES
    LL_TEST_ADDITIONAL_LIBRARIES "${test_libs}"
  )

  set_source_files_properties(
    llworldmap.cpp
    llworldmipmap.cpp
    PROPERTIES
    LL_TEST_ADDITIONAL_SOURCE_FILES
    tests/llviewertexture_stub.cpp
  )

  set_source_files_properties(
    llmediadataclient.cpp
    PROPERTIES
    LL_TEST_ADDITIONAL_LIBRARIES llprimitive
  )

  set_source_files_properties(
    lllogininstance.cpp
    PROPERTIES
    LL_TEST_ADDITIONAL_SOURCE_FILES llversioninfo.cpp
  )

  set_property( SOURCE
          ${viewer_TEST_SOURCE_FILES}
          PROPERTY
          LL_TEST_ADDITIONAL_LIBRARIES ${test_libs}
  )

  LL_ADD_PROJECT_UNIT_TESTS(${VIEWER_BINARY_NAME} "${viewer_TEST_SOURCE_FILES}")

  #set(TEST_DEBUG on)

  set(test_libs
          llfilesystem
          llmath
          llcommon
          llmessage
          llcorehttp
          llxml
          llui
          llplugin
          llappearance
          lllogin
          llprimitive
          lllogin
          )

  if (DARWIN)
    list(APPEND test_libs "-framework Security" "-framework CoreFoundation")
  endif ()

  LL_ADD_INTEGRATION_TEST(cppfeatures
    ""
    "${test_libs}"
    )

  LL_ADD_INTEGRATION_TEST(llsechandler_basic
    "llsechandler_basic.cpp;wolfkeystore.cpp;wolflogscrub.cpp"
    "${test_libs}"
    )

  LL_ADD_INTEGRATION_TEST(llsecapi
     llsecapi.cpp
    "${test_libs}"
    )
  if (NOT OPENSIM)#<FS:AW optional opensim support>
    set(llslurl_test_sources
        llslurl.cpp
        llviewernetwork.cpp
    )
  endif (NOT OPENSIM)#<FS:AW optional opensim support>

# RLVa - incompatible
#  LL_ADD_INTEGRATION_TEST(llslurl
#     "${llslurl_test_sources}"
#    "${test_libs}"
#    )

  set(llviewercontrollistener_test_sources
    llviewercontrollistener.cpp
    ../llxml/llcontrol.cpp
    ../llxml/llxmltree.cpp
    ../llxml/llxmlparser.cpp
    ../llcommon/commoncontrol.cpp
    )

  LL_ADD_INTEGRATION_TEST(llviewercontrollistener
    "${llviewercontrollistener_test_sources}"
    "${test_libs}"
    )

  LL_ADD_INTEGRATION_TEST(llviewernetwork
     llviewernetwork.cpp
    "${test_libs}"
    )

  LL_ADD_INTEGRATION_TEST(llviewerassetstats
    llviewerassetstats.cpp
    "${test_libs}"
    )

# LL_ADD_INTEGRATION_TEST(llhttpretrypolicy "llhttpretrypolicy.cpp" "${test_libs}")

  #ADD_VIEWER_BUILD_TEST(llmemoryview viewer)
  #ADD_VIEWER_BUILD_TEST(llagentaccess viewer)
  #ADD_VIEWER_BUILD_TEST(lltextureinfo viewer)
  #ADD_VIEWER_BUILD_TEST(lltextureinfodetails viewer)


endif (LL_TESTS)

# On-demand WolfViewer security test targets (built directly even when LL_TESTS=OFF).
add_executable(wolf_sechandler_tests EXCLUDE_FROM_ALL
    tests/llsechandler_basic_test.cpp
    ${CMAKE_SOURCE_DIR}/test/test.cpp
    ${CMAKE_SOURCE_DIR}/test/lltut.cpp
    llsechandler_basic.cpp
    wolfkeystore.cpp
    wolflogscrub.cpp
    )
set_target_properties(wolf_sechandler_tests PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${EXE_STAGING_DIR}"
    COMPILE_DEFINITIONS "LL_TEST=llsechandler_basic;LL_TEST_llsechandler_basic"
    )
target_include_directories(wolf_sechandler_tests PRIVATE
    ${LIBS_OPEN_DIR}/test
    ${CMAKE_CURRENT_SOURCE_DIR}
    )
set(wolf_sechandler_test_libs
    llfilesystem
    llmath
    llcommon
    llmessage
    llcorehttp
    llxml
    llui
    llplugin
    llappearance
    lllogin
    llprimitive
    )
if (DARWIN)
    list(APPEND wolf_sechandler_test_libs "-framework Security" "-framework CoreFoundation")
endif ()
target_link_libraries(wolf_sechandler_tests ${wolf_sechandler_test_libs})

add_executable(wolf_secretstore_tests EXCLUDE_FROM_ALL
    tests/wolfsecretstore_test.cpp
    ${CMAKE_SOURCE_DIR}/test/test.cpp
    ${CMAKE_SOURCE_DIR}/test/lltut.cpp
    wolfsecretstore.cpp
    llsechandler_basic.cpp
    wolfkeystore.cpp
    )
set_target_properties(wolf_secretstore_tests PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${EXE_STAGING_DIR}"
    COMPILE_DEFINITIONS "LL_TEST=wolfsecretstore;LL_TEST_wolfsecretstore"
    )
target_include_directories(wolf_secretstore_tests PRIVATE
    ${LIBS_OPEN_DIR}/test
    ${CMAKE_CURRENT_SOURCE_DIR}
    $<TARGET_PROPERTY:llmessage,INTERFACE_INCLUDE_DIRECTORIES>
    $<TARGET_PROPERTY:llui,INTERFACE_INCLUDE_DIRECTORIES>
    $<TARGET_PROPERTY:llplugin,INTERFACE_INCLUDE_DIRECTORIES>
    $<TARGET_PROPERTY:llappearance,INTERFACE_INCLUDE_DIRECTORIES>
    $<TARGET_PROPERTY:lllogin,INTERFACE_INCLUDE_DIRECTORIES>
    $<TARGET_PROPERTY:llprimitive,INTERFACE_INCLUDE_DIRECTORIES>
    )
set(wolf_secretstore_test_libs
    llfilesystem
    llmath
    llcommon
    llmessage
    llcorehttp
    llxml
    )
if (DARWIN)
    list(APPEND wolf_secretstore_test_libs "-framework Security" "-framework CoreFoundation")
endif ()
target_link_libraries(wolf_secretstore_tests ${wolf_secretstore_test_libs})

check_message_template(${VIEWER_BINARY_NAME})
