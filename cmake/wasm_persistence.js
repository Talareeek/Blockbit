// Mount the browser's persistent store before main() loads settings or worlds.
var Module = typeof Module !== 'undefined' ? Module : {};
Module.preRun = Module.preRun || [];
Module.preRun.push(function() {
  if (typeof ENVIRONMENT_IS_PTHREAD !== 'undefined' && ENVIRONMENT_IS_PTHREAD) return;
  var mountPoint = '/home/web_user';
  FS.mkdirTree(mountPoint);
  FS.mount(IDBFS, {}, mountPoint);

  var dependency = 'blockbit-idbfs-initial-sync';
  addRunDependency(dependency);
  FS.syncfs(true, function(error) {
    if (error) console.error('Blockbit: failed loading browser saves', error);
    removeRunDependency(dependency);
  });
});
